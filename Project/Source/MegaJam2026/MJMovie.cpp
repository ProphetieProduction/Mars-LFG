#include "MJMovie.h"
#include "MJCore.h"
#include "MJUi.h"
#include "MJGameMode.h"
#include "MJUserSettings.h"
#include "MediaPlayer.h"
#include "MediaTexture.h"
#include "MediaSoundComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Paths.h"
#include "Styling/SlateBrush.h"
#include "UObject/GCObject.h"

namespace
{
	const TCHAR* StateName(MJMovie::EState S)
	{
		switch (S)
		{
		case MJMovie::EState::Opening: return TEXT("Opening");
		case MJMovie::EState::Playing: return TEXT("Playing");
		case MJMovie::EState::Paused:  return TEXT("Paused");
		default:                       return TEXT("Closed");
		}
	}

	/** The media objects, kept alive while a film screen exists. */
	struct FHolder : public FGCObject
	{
		TObjectPtr<UMediaPlayer> Player;
		TObjectPtr<UMediaTexture> Texture;
		TObjectPtr<UMediaSoundComponent> Sound;
		virtual void AddReferencedObjects(FReferenceCollector& Collector) override
		{
			Collector.AddReferencedObject(Player);
			Collector.AddReferencedObject(Texture);
			Collector.AddReferencedObject(Sound);
		}
		virtual FString GetReferencerName() const override { return TEXT("MJMovie"); }
	};

	struct FFilm
	{
		TUniquePtr<FHolder> Media;
		TWeakObjectPtr<UWorld> World;
		TArray<FString> Names;
		int32 Index = -1;
		MJMovie::EUse Use = MJMovie::EUse::Boot;
		MJMovie::EState State = MJMovie::EState::Closed;
		bool bSkippable = false;
		bool bUserClosed = false;
		TFunction<void(bool)> OnDone;
		float Clock = 0.0f;     // seconds in the current state
		FSlateBrush Brush;
		// The player (EUse::Player): speed, magnifier, the control bar.
		float Rate = 1.0f;
		bool bLens = false;
		FVector2D LensAt = FVector2D(960.0, 540.0);
		FSlateBrush LensBrush;
		float BarLeft = 0.0f;   // seconds the bar stays up after the last input
		float LensZoom = 2.5f;  // the magnifier's power, set with the wheel (LensZoomMin..LensZoomMax)
		double PausedAt = 0.0;  // where the film stands while paused: frame stepping and clicks on the bar move it
		FString Note;           // a short line over the bar (a speed the film cannot do)
		float NoteLeft = 0.0f;
		/** Fallback for a slow speed the player refuses: x1 and pause in turn, in short beats (the sound is cut below x1 anyway). */
		bool bStepped = false;
		float StepClock = 0.0f;
		/** What can be clicked on the bar, rebuilt at each paint: 0 play/pause, 1..3 speeds, 4 magnifier, 5 close, 6 the progress line. */
		struct FHit { int32 What; FVector2D Min; FVector2D Max; };
		TArray<FHit> Hits;
	};
	const float Rates[3] = { 0.5f, 1.0f, 2.0f };
	const float LensHalf = 190.0f; // the lens is 380 units square
	const float LensZoomStart = 2.5f, LensZoomMin = 1.5f, LensZoomMax = 4.0f, LensZoomStep = 0.25f; // the wheel moves it in these steps
	const float BarHold = 2.0f;    // seconds the bar stays up after the mouse last moved
	const float BarWidth = 780.0f; // small and centred
	const float StepBeat = 0.08f;  // fallback: seconds of x1, then as many paused
	FFilm Film;

	/** Development: force the x0.5 fallback, to check it on a machine whose player takes x0.5. */
	int32 GMovieForceStep = 0;
	FAutoConsoleVariableRef CVarMovieForceStep(TEXT("mj.MovieForceStep"), GMovieForceStep,
		TEXT("1: the film player plays x0.5 by stepping (x1 and pause in turn), as if the media player refused x0.5 (development)."));

	void SetState(MJMovie::EState Next)
	{
		if (Next == Film.State) { return; }
		UE_LOG(LogMJ, Log, TEXT("Movie: %s -> %s"), StateName(Film.State), StateName(Next));
		Film.State = Next;
		Film.Clock = 0.0f;
	}

	void Finish(bool bNotify)
	{
		if (Film.State == MJMovie::EState::Closed) { return; }
		const bool bCompleted = !Film.bUserClosed;
		if (Film.Media.IsValid())
		{
			if (Film.Media->Player) { Film.Media->Player->Close(); }
			if (Film.Media->Sound)
			{
				Film.Media->Sound->Stop();
				if (Film.Media->Sound->IsRegistered()) { Film.Media->Sound->UnregisterComponent(); }
			}
		}
		Film.Media.Reset();
		Film.Brush = FSlateBrush();
		SetState(MJMovie::EState::Closed);
		UE_LOG(LogMJ, Log, TEXT("Movie: closed (%s)"), bCompleted ? TEXT("watched to the end") : TEXT("closed by the player"));
		TFunction<void(bool)> Done = MoveTemp(Film.OnDone);
		Film.OnDone = nullptr;
		if (bNotify && Done) { Done(bCompleted); }
	}

	/** The next film of the list, or the end. A film that is missing or does not open is passed, never waited for. */
	void Next()
	{
		while (++Film.Index < Film.Names.Num())
		{
			const FString Path = MJMovie::File(Film.Names[Film.Index]);
			const bool bThere = IFileManager::Get().FileExists(*Path);
			UE_LOG(LogMJ, Log, TEXT("Movie: %s (%s)"), *Path, bThere ? TEXT("found") : TEXT("missing"));
			if (bThere && Film.Media.IsValid() && Film.Media->Player && Film.Media->Player->OpenFile(Path))
			{
				SetState(MJMovie::EState::Opening);
				Film.Clock = 0.0f;
				return;
			}
			UE_LOG(LogMJ, Warning, TEXT("Movie: %s could not be opened, passed"), *Film.Names[Film.Index]);
		}
		Finish(true);
	}

	/** The film's own mix, under the master volume. At x0.5 and x2 the sound is cut: a stretched voice helps nobody. */
	float Volume()
	{
		const UMJUserSettings* Settings = UMJUserSettings::Get();
		const float Master = Settings ? Settings->MasterVolume : 1.0f;
		return FMath::IsNearlyEqual(Film.Rate, 1.0f) ? Master : 0.0f;
	}

	void Poke() { Film.BarLeft = BarHold + 0.4f; } // the last 0.4 s is the fade
	void ApplyRate();

	void TogglePause()
	{
		UMediaPlayer* Player = Film.Media.IsValid() ? Film.Media->Player.Get() : nullptr;
		if (!Player) { return; }
		if (Film.State == MJMovie::EState::Playing)
		{
			Player->Pause();
			Film.PausedAt = Player->GetTime().GetTotalSeconds();
			SetState(MJMovie::EState::Paused);
		}
		else if (Film.State == MJMovie::EState::Paused)
		{
			SetState(MJMovie::EState::Playing);
			ApplyRate(); // Play() alone would go back to x1
		}
		Poke();
	}

	/**
	 * Puts the wanted speed on the player. Only while the film plays: before it is ready, the player
	 * (WmfMedia) answers "no" to every speed but x1, which is why x0.5 was refused when asked too early.
	 * A slow speed it still refuses is played by stepping; a fast one it refuses goes back to x1 with a note.
	 */
	void ApplyRate()
	{
		UMediaPlayer* Player = Film.Media.IsValid() ? Film.Media->Player.Get() : nullptr;
		if (!Player || Film.State != MJMovie::EState::Playing) { return; }
		Film.bStepped = false;
		Film.StepClock = 0.0f;
		if (FMath::IsNearlyEqual(Film.Rate, 1.0f) || (GMovieForceStep == 0 && Player->SetRate(Film.Rate)))
		{
			if (FMath::IsNearlyEqual(Film.Rate, 1.0f)) { Player->SetRate(1.0f); }
			UE_LOG(LogMJ, Log, TEXT("Movie: rate x%.1f on %s (%s)"), Film.Rate, *Player->GetPlayerName().ToString(), FMath::IsNearlyEqual(Film.Rate, 1.0f) ? TEXT("sound on") : TEXT("sound cut"));
			return;
		}
		if (Film.Rate < 1.0f)
		{
			Film.bStepped = true;
			Player->SetRate(1.0f);
			UE_LOG(LogMJ, Log, TEXT("Movie: rate x%.1f refused by %s, played by stepping"), Film.Rate, *Player->GetPlayerName().ToString());
			return;
		}
		UE_LOG(LogMJ, Warning, TEXT("Movie: rate x%.1f refused by %s, back to x1"), Film.Rate, *Player->GetPlayerName().ToString());
		Film.Rate = 1.0f;
		Player->SetRate(1.0f);
		Film.Note = MJ::S(TEXT("movie.rate.no"));
		Film.NoteLeft = 2.5f;
	}

	/** The fallback beat: x1 for StepBeat, paused for StepBeat (x0.5 on average). */
	void TickStep(float RealSeconds)
	{
		UMediaPlayer* Player = Film.Media.IsValid() ? Film.Media->Player.Get() : nullptr;
		if (!Player || !Film.bStepped || Film.State != MJMovie::EState::Playing) { return; }
		const bool bWasOn = FMath::Fmod(Film.StepClock, StepBeat * 2.0f) < StepBeat;
		Film.StepClock += RealSeconds;
		const bool bOn = FMath::Fmod(Film.StepClock, StepBeat * 2.0f) < StepBeat;
		if (bOn != bWasOn) { Player->SetRate(bOn ? 1.0f : 0.0f); }
	}

	/** Remembered at once, put on the player as soon as it plays (see ApplyRate). */
	void SetRate(float Rate)
	{
		if (!Film.Media.IsValid() || FMath::IsNearlyEqual(Rate, Film.Rate)) { Poke(); return; }
		Film.Rate = Rate;
		UE_LOG(LogMJ, Log, TEXT("Movie: x%.1f wanted (%s)"), Rate, StateName(Film.State));
		ApplyRate();
		Poke();
	}

	void StepRate(int32 By)
	{
		int32 Now = 1;
		for (int32 i = 0; i < 3; ++i) { if (FMath::IsNearlyEqual(Rates[i], Film.Rate)) { Now = i; } }
		SetRate(Rates[FMath::Clamp(Now + By, 0, 2)]);
	}

	/** Puts the film at this time (a click on the progress line, a frame step). Paused stays paused. */
	void SeekTo(double Seconds)
	{
		UMediaPlayer* Player = Film.Media.IsValid() ? Film.Media->Player.Get() : nullptr;
		if (!Player || (Film.State != MJMovie::EState::Playing && Film.State != MJMovie::EState::Paused)) { return; }
		const double Total = Player->GetDuration().GetTotalSeconds();
		Seconds = FMath::Clamp(Seconds, 0.0, FMath::Max(0.0, Total - 0.05));
		if (!Player->SupportsSeeking())
		{
			UE_LOG(LogMJ, Warning, TEXT("Movie: %s cannot seek"), *Player->GetPlayerName().ToString());
			return;
		}
		Player->Seek(FTimespan::FromSeconds(Seconds));
		Film.PausedAt = Seconds;
		UE_LOG(LogMJ, Log, TEXT("Movie: seek to %.2f s of %.2f s"), Seconds, Total);
		Poke();
	}
	
	/** Paused: one picture forward or back. */
	void StepFrame(int32 Direction)
	{
		UMediaPlayer* Player = Film.Media.IsValid() ? Film.Media->Player.Get() : nullptr;
		if (!Player) { return; }
		float Fps = Player->GetVideoTrackFrameRate(INDEX_NONE, INDEX_NONE);
		if (Fps < 1.0f) { Fps = 24.0f; }
		SeekTo(Film.PausedAt + Direction / (double)Fps);
	}
	
	void ToggleLens()
	{
		Film.bLens = !Film.bLens;
		UE_LOG(LogMJ, Log, TEXT("Movie: magnifier %s"), Film.bLens ? TEXT("on") : TEXT("off"));
		Poke();
	}

	FString Clock(double Seconds)
	{
		const int32 T = FMath::Max(0, FMath::FloorToInt(Seconds));
		return FString::Printf(TEXT("%d:%02d"), T / 60, T % 60);
	}

	/** Where the picture sits: as large as the view allows, its own shape kept, centred. */
	void Frame(const FMJPainter& P, FVector2D& At, FVector2D& Size)
	{
		float Aspect = 16.0f / 9.0f;
		if (Film.Media.IsValid() && Film.Media->Texture && Film.Media->Texture->GetHeight() > 0)
		{
			Aspect = (float)Film.Media->Texture->GetWidth() / (float)Film.Media->Texture->GetHeight();
		}
		Size = FVector2D(P.Size.X, P.Size.X / Aspect);
		if (Size.Y > P.Size.Y) { Size = FVector2D(P.Size.Y * Aspect, P.Size.Y); }
		At = (P.Size - Size) * 0.5f;
	}
}

FString MJMovie::File(const FString& Name)
{
	// Staged as loose files (DirectoriesToAlwaysStageAsNonUFS=Movies): the same place under the project's Content, in the editor and packaged.
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("Movies") / Name);
}

void MJMovie::Open(UWorld* World, const TArray<FString>& Names, EUse InUse, bool bSkippable, TFunction<void(bool)> OnDone)
{
	Finish(false);
	Film.World = World;
	Film.Names = Names;
	Film.Index = -1;
	Film.Use = InUse;
	Film.bSkippable = bSkippable;
	Film.bUserClosed = false;
	Film.OnDone = MoveTemp(OnDone);
	Film.Rate = 1.0f;
	Film.bLens = false;
	Film.LensAt = FVector2D(960.0, 540.0);
	Film.BarLeft = BarHold + 0.4f;
	Film.LensZoom = LensZoomStart;
	Film.PausedAt = 0.0;
	Film.NoteLeft = 0.0f;
	Film.bStepped = false;
	Film.StepClock = 0.0f;
	Film.Hits.Reset();

	Film.Media = MakeUnique<FHolder>();
	UMediaPlayer* Player = NewObject<UMediaPlayer>(GetTransientPackage());
	Player->PlayOnOpen = true;
	Player->SetLooping(false);
	UMediaTexture* Texture = NewObject<UMediaTexture>(GetTransientPackage());
	Texture->AutoClear = true;
	Texture->ClearColor = FLinearColor::Black;
	Texture->SetMediaPlayer(Player);
	Texture->UpdateResource();
	Film.Media->Player = Player;
	Film.Media->Texture = Texture;
	if (World)
	{
		UMediaSoundComponent* Sound = NewObject<UMediaSoundComponent>(World->GetWorldSettings());
		Sound->bIsUISound = true; // heard in a paused game too
		Sound->bAllowSpatialization = false;
		Sound->PrimaryComponentTick.bTickEvenWhenPaused = true;
		Sound->SetMediaPlayer(Player);
		Sound->RegisterComponentWithWorld(World);
		Sound->SetVolumeMultiplier(Volume());
		Sound->Start();
		Film.Media->Sound = Sound;
	}
	Film.Brush = FSlateBrush();
	Film.Brush.SetResourceObject(Texture);
	Film.Brush.ImageSize = FVector2D(1920.0, 1080.0);
	Film.Brush.DrawAs = ESlateBrushDrawType::Image;
	UE_LOG(LogMJ, Log, TEXT("Movie: Closed -> Opening"));
	Film.State = EState::Opening;
	Film.Clock = 0.0f;
	UE_LOG(LogMJ, Log, TEXT("Movie: open %d film(s), %s, %s"), Names.Num(), InUse == EUse::Boot ? TEXT("boot") : TEXT("player"), bSkippable ? TEXT("skippable") : TEXT("not skippable"));
	Next();
}

void MJMovie::Close(bool bNotify)
{
	Film.bUserClosed = true;
	Finish(bNotify);
}

bool MJMovie::IsOpen() { return Film.State != EState::Closed; }
MJMovie::EState MJMovie::State() { return Film.State; }
MJMovie::EUse MJMovie::Use() { return Film.Use; }
int32 MJMovie::Index() { return Film.Index; }

void MJMovie::Tick(float RealSeconds)
{
	if (Film.State == EState::Closed)
	{
		return;
	}
	if (!Film.World.IsValid() || !Film.Media.IsValid() || !Film.Media->Player)
	{
		Finish(false);
		return;
	}
	Film.Clock += RealSeconds;
	Film.BarLeft = FMath::Max(0.0f, Film.BarLeft - RealSeconds);
	Film.NoteLeft = FMath::Max(0.0f, Film.NoteLeft - RealSeconds);
	UMediaPlayer* Player = Film.Media->Player;
	if (Film.Media->Sound) { Film.Media->Sound->SetVolumeMultiplier(Volume()); }
	switch (Film.State)
	{
	case EState::Opening:
		if (Player->HasError() || Film.Clock > 8.0f)
		{
			UE_LOG(LogMJ, Warning, TEXT("Movie: %s did not start, passed"), *Film.Names[Film.Index]);
			Next();
		}
		else if (Player->IsPlaying())
		{
			const FIntPoint Dim = Player->GetVideoTrackDimensions(INDEX_NONE, INDEX_NONE);
			UE_LOG(LogMJ, Log, TEXT("Movie: %s plays, %dx%d, %.1f s, audio tracks %d, sound %s"), *Film.Names[Film.Index], Dim.X, Dim.Y, Player->GetDuration().GetTotalSeconds(),
				Player->GetNumTracks(EMediaPlayerTrack::Audio), Film.Media->Sound && Film.Media->Sound->IsPlaying() ? TEXT("on") : TEXT("off"));
			SetState(EState::Playing);
			if (!FMath::IsNearlyEqual(Film.Rate, 1.0f)) { ApplyRate(); } // a speed chosen while it was opening
		}
		break;
	case EState::Paused:
		// A seek must not wake a paused film.
		if (Player->IsPlaying() && !Player->IsPaused() && Film.Clock > 0.3f) { Player->Pause(); }
		break;
	case EState::Playing:
		TickStep(RealSeconds);
		if (Player->HasError())
		{
			UE_LOG(LogMJ, Warning, TEXT("Movie: %s failed while playing, passed"), *Film.Names[Film.Index]);
			Next();
		}
		else if (Film.Clock > 0.5f && !Player->IsPlaying() && !Player->IsPaused() && !Player->IsBuffering() && !Player->IsPreparing())
		{
			UE_LOG(LogMJ, Log, TEXT("Movie: %s reached its end"), *Film.Names[Film.Index]);
			Next();
		}
		break;
	default:
		break;
	}
}

namespace
{
	/** The magnifier: the picture under the pointer, LensZoom times larger, in a square that follows it. */
	void PaintLens(const FMJPainter& P, FVector2D At, FVector2D Size)
	{
		// The square stays whole inside the picture: near an edge it stops, and shows the edge.
		FVector2D C(FMath::Clamp(Film.LensAt.X, At.X + LensHalf, At.X + Size.X - LensHalf), FMath::Clamp(Film.LensAt.Y, At.Y + LensHalf, At.Y + Size.Y - LensHalf));
		const FVector2D Uv = (C - At) / Size;
		const FVector2D Ext(LensHalf / (Size.X * Film.LensZoom), LensHalf / (Size.Y * Film.LensZoom));
		FVector2D Min = Uv - Ext, Max = Uv + Ext;
		if (Min.X < 0.0) { Max.X -= Min.X; Min.X = 0.0; }
		if (Min.Y < 0.0) { Max.Y -= Min.Y; Min.Y = 0.0; }
		if (Max.X > 1.0) { Min.X -= Max.X - 1.0; Max.X = 1.0; }
		if (Max.Y > 1.0) { Min.Y -= Max.Y - 1.0; Max.Y = 1.0; }
		Film.LensBrush = Film.Brush;
		Film.LensBrush.SetUVRegion(FBox2f(FVector2f(Min), FVector2f(Max)));
		const FVector2D Pos = C - FVector2D(LensHalf, LensHalf);
		FMJPainter L = P;
		L.Layer += 2;
		L.Box(Pos - FVector2D(5.0, 5.0), FVector2D(LensHalf * 2.0 + 10.0, LensHalf * 2.0 + 10.0), MJStyle::Accent);
		++L.Layer;
		L.Image(Pos, FVector2D(LensHalf * 2.0, LensHalf * 2.0), &Film.LensBrush);
		++L.Layer;
		const FString Tag = FString::Printf(TEXT("x%.1f"), Film.LensZoom);
		const FVector2D TagSize = L.Measure(Tag, 2, 16.0f);
		L.Box(Pos + FVector2D(LensHalf * 2.0 - TagSize.X - 14.0, LensHalf * 2.0 - TagSize.Y - 8.0), TagSize + FVector2D(14.0, 8.0), MJStyle::Accent);
		++L.Layer;
		L.Text(Pos + FVector2D(LensHalf * 2.0 - TagSize.X - 7.0, LensHalf * 2.0 - TagSize.Y - 4.0), Tag, 2, 16.0f, MJStyle::Night);
	}

	/** The bar at the bottom, small and centred: a progress line you can click, pause, time, the three speeds, the magnifier, close.
	    It fades after BarHold seconds without the mouse moving (brief 3.35, P1.12). */
	void PaintBar(const FMJPainter& P)
	{
		Film.Hits.Reset();
		const float Alpha = FMath::Clamp(Film.BarLeft / 0.4f, 0.0f, 1.0f);
		if (Alpha <= 0.01f)
		{
			if (Film.State == MJMovie::EState::Paused)
			{
				// Bar away, film paused: two small bars in the corner say so.
				FMJPainter G = P;
				G.Layer += 6;
				const FVector2D At(P.Size.X - 84.0f, 48.0f);
				G.Box(At, FVector2D(10.0f, 32.0f), FLinearColor(1.0f, 1.0f, 1.0f, 0.55f));
				G.Box(At + FVector2D(20.0f, 0.0f), FVector2D(10.0f, 32.0f), FLinearColor(1.0f, 1.0f, 1.0f, 0.55f));
			}
			return;
		}
		FMJPainter B = P;
		B.Layer += 6;
		const float Width = BarWidth, Height = 60.0f;
		const float Left = (P.Size.X - Width) * 0.5f;
		const float Top = 1080.0f - 104.0f;
		B.RBox(FVector2D(Left, Top), FVector2D(Width, Height), 12.0f, FLinearColor(0.02f, 0.02f, 0.022f, 0.74f * Alpha));
		++B.Layer;

		// Progress: a thin line, and a taller strip around it that takes the click (a click lands there in the film).
		const UMediaPlayer* Player = Film.Media.IsValid() ? Film.Media->Player.Get() : nullptr;
		const double Now = Film.State == MJMovie::EState::Paused ? Film.PausedAt : (Player ? Player->GetTime().GetTotalSeconds() : 0.0);
		const double Total = Player ? Player->GetDuration().GetTotalSeconds() : 0.0;
		const float Done = Total > 0.0 ? FMath::Clamp((float)(Now / Total), 0.0f, 1.0f) : 0.0f;
		const float TrackL = Left + 18.0f, TrackW = Width - 36.0f, TrackY = Top + 12.0f;
		B.Box(FVector2D(TrackL, TrackY - 2.0f), FVector2D(TrackW, 4.0f), FLinearColor(1.0f, 1.0f, 1.0f, 0.2f * Alpha));
		B.Box(FVector2D(TrackL, TrackY - 2.0f), FVector2D(TrackW * Done, 4.0f), MJStyle::Accent.CopyWithNewOpacity(Alpha));
		B.Box(FVector2D(TrackL + TrackW * Done - 3.0f, TrackY - 7.0f), FVector2D(6.0f, 14.0f), MJStyle::Ink.CopyWithNewOpacity(Alpha));
		Film.Hits.Add({ 6, FVector2D(TrackL, TrackY - 10.0f), FVector2D(TrackL + TrackW, TrackY + 10.0f) });

		const float RowY = Top + 26.0f, RowH = 28.0f;
		auto Button = [&](int32 What, float X, float W, const FString& Label, bool bLit)
		{
			const FVector2D Pos(X, RowY);
			const FVector2D Sz(W, RowH);
			B.RBox(Pos, Sz, 7.0f, bLit ? MJStyle::Accent.CopyWithNewOpacity(Alpha) : FLinearColor(1.0f, 1.0f, 1.0f, 0.10f * Alpha));
			FMJPainter T = B;
			++T.Layer;
			T.TextCentred(Pos + Sz * 0.5f, Label, 1, 16.0f, (bLit ? MJStyle::Night : MJStyle::Ink).CopyWithNewOpacity(Alpha));
			Film.Hits.Add({ What, Pos, Pos + Sz });
		};

		const bool bPaused = Film.State == MJMovie::EState::Paused;
		Button(0, Left + 18.0f, 78.0f, MJ::S(bPaused ? TEXT("movie.play") : TEXT("movie.pause")), bPaused);
		B.Text(FVector2D(Left + 112.0f, RowY + 3.0f), Clock(Now) + TEXT(" / ") + Clock(Total), 0, 17.0f, MJStyle::Ink.CopyWithNewOpacity(Alpha));

		// From the right: close, magnifier, then the speeds.
		float X = Left + Width - 18.0f - 74.0f;
		Button(5, X, 74.0f, MJ::S(TEXT("movie.close")), false);
		X -= 8.0f + 108.0f;
		Button(4, X, 108.0f, MJ::S(TEXT("movie.lens")), Film.bLens);
		X -= 14.0f;
		for (int32 i = 2; i >= 0; --i)
		{
			X -= 54.0f;
			const FString Label = i == 0 ? TEXT("x0.5") : (i == 1 ? TEXT("x1") : TEXT("x2"));
			Button(1 + i, X, 48.0f, Label, FMath::IsNearlyEqual(Rates[i], Film.Rate));
		}
		if (!FMath::IsNearlyEqual(Film.Rate, 1.0f))
		{
			const FString Muted = MJ::S(TEXT("movie.muted"));
			B.TextCentred(FVector2D(P.Size.X * 0.5f, Top - 18.0f), Muted, 0, 15.0f, MJStyle::Dim.CopyWithNewOpacity(Alpha));
		}

		// The keys for the device in hand, small, under the bar; and a short note when a speed is refused.
		const FString Hints = MJ::S(MJ::UsingGamepad() ? TEXT("movie.hints.pad") : TEXT("movie.hints.keys"));
		B.TextCentred(FVector2D(P.Size.X * 0.5f, Top + Height + 12.0f), Hints, 0, 14.0f, MJStyle::Dim.CopyWithNewOpacity(0.85f * Alpha));
		if (Film.NoteLeft > 0.0f)
		{
			B.TextCentred(FVector2D(P.Size.X * 0.5f, Top - 44.0f), Film.Note, 1, 20.0f, MJStyle::Ink.CopyWithNewOpacity(FMath::Clamp(Film.NoteLeft, 0.0f, 1.0f)));
		}
	}
}

void MJMovie::Paint(const FMJPainter& P)
{
	if (Film.State == EState::Closed)
	{
		return;
	}
	P.Box(FVector2D::ZeroVector, P.Size, FLinearColor::Black);
	FVector2D At, Size;
	Frame(P, At, Size);
	const bool bPicture = Film.Media.IsValid() && Film.Media->Texture && Film.State != EState::Opening;
	if (bPicture)
	{
		Film.Brush.ImageSize = FVector2D(FMath::Max(1, Film.Media->Texture->GetWidth()), FMath::Max(1, Film.Media->Texture->GetHeight()));
		FMJPainter Over = P;
		++Over.Layer;
		Over.Image(At, Size, &Film.Brush);
	}
	if (Film.Use == EUse::Player)
	{
		if (bPicture && Film.bLens) { PaintLens(P, At, Size); }
		PaintBar(P);
	}
	else if (Film.bSkippable)
	{
		// A quiet hint in the bottom right corner, with the key of the device in hand.
		FMJPainter Hint = P;
		Hint.Layer += 2;
		const FString Line = MJ::S(MJ::UsingGamepad() ? TEXT("movie.skip.pad") : TEXT("movie.skip.keys"));
		const FVector2D Sz = Hint.Measure(Line, 0, 17.0f);
		Hint.Text(FVector2D(P.Size.X - Sz.X - 48.0f, P.Size.Y - Sz.Y - 36.0f), Line, 0, 17.0f, MJStyle::Dim.CopyWithNewOpacity(0.75f));
	}
}

void MJMovie::Key(const FKey& Key, bool bRepeat)
{
	if (Film.State == EState::Closed)
	{
		return;
	}
	const bool bLeave = Key == EKeys::Escape || Key == EKeys::Gamepad_FaceButton_Right || Key == EKeys::Gamepad_Special_Left;
	if (Film.Use == EUse::Boot)
	{
		const bool bSkipKey = bLeave || Key == EKeys::SpaceBar || Key == EKeys::Enter || Key == EKeys::Gamepad_FaceButton_Bottom || Key == EKeys::Gamepad_Special_Right;
		if (!bRepeat && bSkipKey && Film.bSkippable)
		{
			UE_LOG(LogMJ, Log, TEXT("Movie: skipped (%s)"), *Key.ToString());
			Close(true);
		}
		return;
	}
	// The player. A held arrow keeps the magnifier moving; everything else acts once per press.
	const float Step = 48.0f;
	// Paused: the left and right arrows go one picture back or forward (held, they run on).
	if (Film.State == EState::Paused && (Key == EKeys::Left || Key == EKeys::Right || Key == EKeys::Gamepad_DPad_Left || Key == EKeys::Gamepad_DPad_Right))
	{
		StepFrame((Key == EKeys::Left || Key == EKeys::Gamepad_DPad_Left) ? -1 : 1);
		return;
	}
	FVector2D Move = FVector2D::ZeroVector;
	if (Key == EKeys::Left || Key == EKeys::A || Key == EKeys::Q || Key == EKeys::Gamepad_DPad_Left || Key == EKeys::Gamepad_LeftStick_Left) { Move.X = -Step; }
	else if (Key == EKeys::Right || Key == EKeys::D || Key == EKeys::Gamepad_DPad_Right || Key == EKeys::Gamepad_LeftStick_Right) { Move.X = Step; }
	else if (Key == EKeys::Up || Key == EKeys::W || Key == EKeys::Z || Key == EKeys::Gamepad_DPad_Up || Key == EKeys::Gamepad_LeftStick_Up) { Move.Y = -Step; }
	else if (Key == EKeys::Down || Key == EKeys::S || Key == EKeys::Gamepad_DPad_Down || Key == EKeys::Gamepad_LeftStick_Down) { Move.Y = Step; }
	if (!Move.IsZero())
	{
		if (Film.bLens) { Film.LensAt = Film.LensAt + Move; }
		Poke();
		return;
	}
	if (bRepeat)
	{
		return;
	}
	if (bLeave)
	{
		UE_LOG(LogMJ, Log, TEXT("Movie: closed with %s"), *Key.ToString());
		Close(true);
	}
	else if (Key == EKeys::SpaceBar || Key == EKeys::Enter || Key == EKeys::K || Key == EKeys::P || Key == EKeys::Gamepad_FaceButton_Bottom || Key == EKeys::Gamepad_Special_Right) { TogglePause(); }
	else if (Key == EKeys::One || Key == EKeys::NumPadOne) { SetRate(0.5f); }
	else if (Key == EKeys::Two || Key == EKeys::NumPadTwo) { SetRate(1.0f); }
	else if (Key == EKeys::Three || Key == EKeys::NumPadThree) { SetRate(2.0f); }
	else if (Key == EKeys::Hyphen || Key == EKeys::Subtract || Key == EKeys::Gamepad_LeftShoulder || Key == EKeys::Gamepad_LeftTrigger) { StepRate(-1); }
	else if (Key == EKeys::Equals || Key == EKeys::Add || Key == EKeys::Gamepad_RightShoulder || Key == EKeys::Gamepad_RightTrigger) { StepRate(1); }
	else if (Key == EKeys::M || Key == EKeys::L || Key == EKeys::Gamepad_FaceButton_Top || Key == EKeys::Gamepad_FaceButton_Left) { ToggleLens(); }
	else { Poke(); }
}

void MJMovie::Pointer(FVector2D Point)
{
	if (Film.State == EState::Closed || Film.Use != EUse::Player)
	{
		return;
	}
	Film.LensAt = Point;
	Poke();
}

void MJMovie::Wheel(float Delta)
{
	if (Film.State == EState::Closed || Film.Use != EUse::Player || FMath::IsNearlyZero(Delta))
	{
		return;
	}
	Film.LensZoom = FMath::Clamp(Film.LensZoom + (Delta > 0.0f ? LensZoomStep : -LensZoomStep), LensZoomMin, LensZoomMax);
	Film.bLens = true; // turning the wheel brings the magnifier up
	UE_LOG(LogMJ, Log, TEXT("Movie: magnifier power x%.2f"), Film.LensZoom);
	Poke();
}

void MJMovie::Click(FVector2D Point, const FKey& Button)
{
	if (Film.State == EState::Closed)
	{
		return;
	}
	if (Film.Use == EUse::Boot)
	{
		if (Film.bSkippable)
		{
			UE_LOG(LogMJ, Log, TEXT("Movie: skipped (click)"));
			Close(true);
		}
		return;
	}
	Film.LensAt = Point;
	for (const FFilm::FHit& Hit : Film.Hits)
	{
		if (Point.X >= Hit.Min.X && Point.X <= Hit.Max.X && Point.Y >= Hit.Min.Y && Point.Y <= Hit.Max.Y)
		{
			switch (Hit.What)
			{
			case 0: TogglePause(); break;
			case 1: case 2: case 3: SetRate(Rates[Hit.What - 1]); break;
			case 4: ToggleLens(); break;
			case 6:
			{
				const UMediaPlayer* Player = Film.Media.IsValid() ? Film.Media->Player.Get() : nullptr;
				const float Frac = FMath::Clamp((float)(Point.X - Hit.Min.X) / FMath::Max(1.0f, (float)(Hit.Max.X - Hit.Min.X)), 0.0f, 1.0f);
				if (Player) { SeekTo(Frac * Player->GetDuration().GetTotalSeconds()); }
				break;
			}
			default: Close(true); break;
			}
			return;
		}
	}
	// On the picture: left click pauses or plays, right click takes the magnifier out or puts it away.
	if (Button == EKeys::RightMouseButton) { ToggleLens(); }
	else { TogglePause(); }
}

void MJMovie::SetForTest(float Rate, bool bLens, FVector2D LensAt, bool bPaused)
{
	if (Film.State == EState::Closed) { return; }
	SetRate(Rate);
	if (Film.bLens != bLens) { ToggleLens(); }
	Film.LensAt = LensAt;
	if (bPaused != (Film.State == EState::Paused) && Film.State != EState::Opening) { TogglePause(); }
}

float MJMovie::Rate() { return Film.Rate; }
bool MJMovie::LensOn() { return Film.bLens; }

// ---------------------------------------------------------------------------------------------
// The film screen on the HUD stack

void AMJHUD::OpenMovie(const TArray<FString>& Names, MJMovie::EUse InUse, bool bSkippable, TFunction<void(bool)> OnDone)
{
	if (MJMovie::IsOpen())
	{
		// One film screen at a time: a second one would leave an empty black screen on the stack after the first ends.
		UE_LOG(LogMJ, Warning, TEXT("Movie: a film is already open, the second request is ignored"));
		return;
	}
	TWeakObjectPtr<AMJHUD> Self(this);
	Push([]()
	{
		FMJScreen S;
		S.Id = TEXT("Movie");
		S.bFullShade = true;
		S.OnBack = []() {};
		return S;
	});
	MJMovie::Open(GetWorld(), Names, InUse, bSkippable, [Self, OnDone](bool bCompleted)
	{
		if (AMJHUD* Hud = Self.Get())
		{
			if (Hud->TopId() == TEXT("Movie")) { Hud->Pop(); }
		}
		if (OnDone) { OnDone(bCompleted); }
	});
}

// ---------------------------------------------------------------------------------------------
// Development commands

namespace
{
	FAutoConsoleCommandWithWorldAndArgs GIntroCommand(
		TEXT("mj.Intro"),
		TEXT("From the main menu: play the launch films again (ident, then the ad)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World)
		{
			AMJGameMode* Game = World ? World->GetAuthGameMode<AMJGameMode>() : nullptr;
			if (Game && Game->App() == EMJApp::MainMenu)
			{
				Game->StartIntro();
			}
		}));

	FAutoConsoleCommandWithWorldAndArgs GMovieCommand(
		TEXT("mj.Movie"),
		TEXT("mj.Movie ad|credits|ident: open one of our films in the video player (development)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			AMJHUD* Hud = World && World->GetFirstPlayerController() ? Cast<AMJHUD>(World->GetFirstPlayerController()->GetHUD()) : nullptr;
			const FString Which = Args.Num() > 0 ? Args[0] : TEXT("ad");
			const FString Name = Which == TEXT("credits") ? TEXT("credits_v3_1080p_web.mp4") : (Which == TEXT("ident") ? TEXT("Prophetie.mp4") : (Which == TEXT("ad") ? TEXT("garfield_ad_v7_1080p_web.mp4") : Which));
			if (Hud && !MJMovie::IsOpen()) { Hud->OpenMovie({ Name }, MJMovie::EUse::Player, true, nullptr); }
		}));

	FAutoConsoleCommand GMovieSetCommand(
		TEXT("mj.MovieSet"),
		TEXT("mj.MovieSet <rate 0.5|1|2> <magnifier 0|1> [x y in 1080p units] [paused 0|1]: set the open player, for captures (development)."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			const float Rate = Args.Num() > 0 ? FCString::Atof(*Args[0]) : 1.0f;
			const bool bLens = Args.Num() > 1 && Args[1] == TEXT("1");
			const FVector2D At(Args.Num() > 3 ? FCString::Atof(*Args[2]) : 960.0f, Args.Num() > 3 ? FCString::Atof(*Args[3]) : 540.0f);
			const bool bPaused = Args.Num() > 4 && Args[4] == TEXT("1");
			MJMovie::SetForTest(Rate, bLens, At, bPaused);
		}));
}
