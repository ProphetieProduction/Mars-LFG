// In-game HUD: Garf's block (suit, objective, guidance, clock), prompts, the truck's gauges,
// who is speaking (top right), the card of an object, and the placement hints.
#include "MJUi.h"
#include "MJCore.h"
#include "MJGameMode.h"
#include "MJPlayer.h"
#include "MJWorld.h"
#include "MJMap.h"
#include "Framework/Application/SlateApplication.h"
#include "Camera/PlayerCameraManager.h"
#include "HAL/PlatformTime.h"

namespace
{
	FLinearColor SuitColour(float Suit)
	{
		return Suit <= 10.0f ? MJStyle::Bad : (Suit <= 25.0f ? FLinearColor(0.98f, 0.7f, 0.2f) : MJStyle::Good);
	}

	FLinearColor Faded(const FLinearColor& Colour, float Alpha)
	{
		return FLinearColor(Colour.R, Colour.G, Colour.B, Colour.A * Alpha);
	}

	FLinearColor WhoColour(FName Who)
	{
		if (Who == TEXT("garf")) { return MJStyle::Accent; }
		if (Who == TEXT("odette")) { return FLinearColor(0.62f, 0.82f, 1.0f); }
		if (Who == TEXT("elias")) { return MJStyle::Ink; }
		if (Who == TEXT("lena")) { return FLinearColor(0.72f, 0.92f, 0.66f); }
		if (Who == TEXT("hiro")) { return FLinearColor(0.98f, 0.82f, 0.5f); }
		return FLinearColor(0.93f, 0.68f, 0.82f);
	}

	void Bar(const FMJPainter& P, FVector2D Pos, float Width, float Ratio, const FLinearColor& Colour, float Height = 7.0f)
	{
		P.Box(Pos, FVector2D(Width, Height), FLinearColor(1, 1, 1, 0.14f));
		P.Box(Pos, FVector2D(Width * FMath::Clamp(Ratio, 0.0f, 1.0f), Height), Colour);
	}
}

/** The face of who speaks: a picture if there is one, Garf's mark, or an initial in a ring. Odette's image lives a little. */
void MJPaintFace(const FMJPainter& P, FName Who, FVector2D Pos, float Size, double Now, bool bMotion, bool bSpeaking)
{
	const FLinearColor Colour = WhoColour(Who);
	if (Who == TEXT("garf"))
	{
		P.Garf(Pos + FVector2D(Size, Size) * 0.5f, Size, 1.0f, (bSpeaking && bMotion) ? 0.5f + 0.5f * static_cast<float>(FMath::Sin(Now * 9.0)) : 0.0f);
		return;
	}
	FMJPainter Q = P;
	Q.RBox(Pos, FVector2D(Size, Size), Size * 0.12f, FLinearColor(0.02f, 0.025f, 0.035f, 1.0f));
	++Q.Layer;
	const FSlateBrush* Picture = MJStyle::Image(TEXT("P_") + Who.ToString());
	const bool bOrbit = Who == TEXT("odette");
	if (bOrbit && bMotion)
	{
		// Odette moves (brief 3.3): two seamless loops at twelve frames a second, one while she talks and one at rest,
		// P_odette_talk_00.. and P_odette_idle_00.. in Content/Data/Ui. The frames are counted, not listed: to change her
		// (the lip sync to come), drop in new numbered PNGs, any number up to 200. PreloadOdette decodes them at the menu.
		static int32 TalkFrames = -1, IdleFrames = -1;
		auto Count = [](const TCHAR* Set)
		{
			int32 N = 0;
			while (N < 200 && MJStyle::Image(FString::Printf(TEXT("P_odette_%s_%02d"), Set, N))) { ++N; }
			return N;
		};
		if (TalkFrames < 0) { TalkFrames = Count(TEXT("talk")); IdleFrames = Count(TEXT("idle")); }
		const bool bTalk = bSpeaking && TalkFrames > 1;
		const int32 Frames = bTalk ? TalkFrames : IdleFrames;
		if (Frames > 1)
		{
			Picture = MJStyle::Image(FString::Printf(TEXT("P_odette_%s_%02d"), bTalk ? TEXT("talk") : TEXT("idle"), (int32)(Now * 12.0) % Frames));
		}
	}
	if (Picture)
	{
		// From orbit the picture is never quite still: it drifts and the link breathes.
		const float Drift = (bOrbit && bMotion) ? 1.0f : 0.0f;
		const FVector2D Shift(static_cast<float>(FMath::Sin(Now * 0.7)) * 1.6f * Drift, static_cast<float>(FMath::Sin(Now * 0.9 + 1.0)) * 1.2f * Drift);
		const float Flicker = (bOrbit && bMotion) ? 0.93f + 0.07f * static_cast<float>(FMath::Sin(Now * 23.0) * FMath::Sin(Now * 3.1)) : 1.0f;
		Q.Image(Pos + FVector2D(3.0f, 3.0f) + Shift, FVector2D(Size - 6.0f, Size - 6.0f), Picture, FLinearColor(Flicker, Flicker, Flicker, 1.0f));
	}
	else
	{
		Q.Ring(Pos + FVector2D(Size, Size) * 0.5f, Size * 0.33f, Colour, 2.5f);
		const FString Initial = MJ::S(TEXT("who.") + Who.ToString()).Left(1);
		Q.TextCentred(Pos + FVector2D(Size * 0.5f, Size * 0.5f - Size * 0.2f), Initial, 2, Size * 0.36f, Colour);
	}
	++Q.Layer;
	if (bOrbit && bMotion)
	{
		// Scan lines, and one brighter line that travels down the image.
		for (float Y = 4.0f; Y < Size - 4.0f; Y += 4.0f)
		{
			Q.Box(Pos + FVector2D(3.0f, Y), FVector2D(Size - 6.0f, 1.0f), FLinearColor(0.0f, 0.0f, 0.0f, 0.22f));
		}
		const float Travel = static_cast<float>(FMath::Fmod(Now * 0.35, 1.0)) * (Size - 10.0f);
		Q.Box(Pos + FVector2D(3.0f, 4.0f + Travel), FVector2D(Size - 6.0f, 3.0f), FLinearColor(0.7f, 0.85f, 1.0f, 0.2f));
	}
	Q.Lines({ Pos, Pos + FVector2D(Size, 0), Pos + FVector2D(Size, Size), Pos + FVector2D(0, Size), Pos }, Faded(Colour, 0.6f), 1.5f);
}

/** "RADIO · COMMON CHANNEL" with its moving signal, "ORBIT · IMAGE LINK", or "COMP". */
void MJPaintChannel(const FMJPainter& P, FName Who, FVector2D Pos, double Now, bool bMotion)
{
	const FLinearColor Colour = WhoColour(Who);
	const bool bComp = Who == TEXT("garf");
	const bool bOrbit = Who == TEXT("odette");
	const FString Label = MJ::S(bComp ? TEXT("comm.comp") : (bOrbit ? TEXT("comm.orbit") : (Who == TEXT("elias") ? TEXT("comm.elias") : TEXT("comm.radio"))));
	float X = Pos.X;
	if (!bComp && !bOrbit)
	{
		// The radio: a line of signal that moves while someone is on the channel.
		for (int32 i = 0; i < 14; ++i)
		{
			const float Wave = bMotion ? static_cast<float>(FMath::Abs(FMath::Sin(Now * 7.0 + i * 0.9) * FMath::Sin(Now * 2.3 + i * 0.37))) : 0.5f;
			const float Height = 3.0f + 11.0f * Wave;
			P.Box(FVector2D(X + i * 4.0f, Pos.Y + 8.0f - Height * 0.5f), FVector2D(2.0f, Height), Faded(Colour, 0.85f));
		}
		X += 64.0f;
	}
	else if (bOrbit)
	{
		const float Blink = bMotion ? 0.5f + 0.5f * static_cast<float>(FMath::Sin(Now * 4.0)) : 1.0f;
		P.Box(FVector2D(X, Pos.Y + 3.0f), FVector2D(9.0f, 9.0f), Faded(FLinearColor(0.95f, 0.25f, 0.2f), 0.4f + 0.6f * Blink));
		X += 18.0f;
	}
	P.Text(FVector2D(X, Pos.Y - 2.0f), Label, 1, 13.5f, Faded(Colour, 0.85f));
}

void AMJHUD::PaintHud(FMJPainter& P) const
{
	const AMJGameMode* GameMode = Game();
	const AMJPlayerController* PC = Player();
	const UMJUserSettings* Settings = UMJUserSettings::Get();
	if (!GameMode || !PC || !Settings || !GameMode->Mission)
	{
		return;
	}
	const FMJFacts& F = GameMode->Mission->Facts;
	const double Now = FSlateApplication::Get().GetCurrentTime();
	const bool bMotion = Settings->MotionAllowed();
	const bool bPanel = PC->CompState() == EMJCompState::Open;
	const EMJAct Act = PC->Act();
	const float TS = P.TextScale;
	const FVector2D Centre(P.Size.X * 0.5, 540.0);

	// The broken windscreen (24d), seen from the cab. On the glass, so under the visor.
	const AMJTruck* Cab = PC->DrivenTruck();
	if (PC->Mode() == EMJPlayerMode::Truck && F.bWindscreenBroken && Cab && !Cab->bGlassOut && Cab->View() == EMJTruckView::Cab && !PC->ThirdPerson())
	{
		// Outils/Truck/make_windscreen_crack.py: the hit on the passenger's side, its cracks and broken rings.
		if (const FSlateBrush* Crack = MJStyle::Image(TEXT("H_WindscreenCrack"))) { P.Image(FVector2D::ZeroVector, P.Size, Crack, FLinearColor(1, 1, 1, 0.9f)); }
		++P.Layer;
	}

	// The helmet: its rim around the view, a gasket, a soft reflection (Outils/Helmet/make_visor.py). Everything
	// else on screen is shown on the inside of the visor.
	// Where there is air the mask is up: the whole visor, its dust and its marks slide up out of view.
	if ((PC->Mode() == EMJPlayerMode::Foot || PC->Mode() == EMJPlayerMode::Truck) && PC->MaskDown() > 0.0f && !PC->ThirdPerson())
	{
		const float Down = FMath::SmoothStep(0.0f, 1.0f, PC->MaskDown());
		const FVector2D Lift(0.0, -(1.0 - Down) * P.Size.Y);
		// Dust settled on the glass, under the rim.
		if (GritFilm > 0.01f)
		{
			if (const FSlateBrush* Grit = MJStyle::Image(TEXT("H_Grit"))) { P.Image(Lift, P.Size, Grit, FLinearColor(1, 1, 1, 0.6f * GritFilm)); }
		}
		// Pass 0.65b: on foot in the storm, dust sheets stream across the view with the wind, and grains tick on the visor
		// (more facing the wind). Flat boxes on the HUD: no cost to speak of. Not with reduced motion.
		const FMJWeatherNow& W = GameMode->WeatherNow();
		if (bMotion && PC->Mode() == EMJPlayerMode::Foot && PC->MaskDown() >= 1.0f && W.Dust > 0.2f && !GameMode->Indoors()) // section 24
		{
			const FRotator ViewRot = PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraRotation() : FRotator::ZeroRotator;
			const FVector Right = FRotationMatrix(ViewRot).GetUnitAxis(EAxis::Y).GetSafeNormal2D();
			const FVector Ahead = ViewRot.Vector().GetSafeNormal2D();
			const float Side = static_cast<float>(FVector::DotProduct(W.WindDir(), Right));           // + : the wind blows to the right of the screen
			const float Facing = FMath::Clamp(static_cast<float>(FVector::DotProduct(Ahead, -W.WindDir())), 0.0f, 1.0f);
			const float Strength = FMath::Clamp((W.Dust - 0.2f) / 0.8f, 0.0f, 1.0f);
			const float Dark = 1.0f - 0.8f * W.Fury;
			const FLinearColor Sand(0.62f * Dark, 0.42f * Dark, 0.26f * Dark, 1.0f);
			auto Hash = [](int32 A, int32 B) { return FMath::Frac(FMath::Sin(A * 12.9898f + B * 78.233f) * 43758.5453f); };
			// Streaks of blown dust (brief 3.3, section 18). They used to be hard horizontal boxes, each on a fixed height and at a
			// fixed speed: they read as scan lines or rain. Now each is a soft wisp that fades in at its head and out at its tail,
			// leans a little and wavers with the wind, takes a new height and a new slant on every pass, and is born and dies
			// on screen rather than sliding across it like a bar.
			const int32 Streaks = FMath::RoundToInt(26.0f * Strength * (0.5f + W.Gust));
			for (int32 i = 0; i < Streaks; ++i)
			{
				const float Speed = (1400.0f + 1600.0f * Hash(i, 1)) * (1.0f + 0.8f * W.Gust);
				const float Length = 120.0f + 300.0f * Hash(i, 2);
				const float Dir = FMath::Abs(Side) > 0.25f ? FMath::Sign(Side) : (Hash(i, 5) < 0.5f ? -1.0f : 1.0f);
				const float Span = P.Size.X + Length;
				const double Travel = Now * Speed + Hash(i, 3) * Span;
				const int32 Pass = FMath::FloorToInt(Travel / Span);
				const float Run = (float)(Travel - (double)Pass * Span);
				const float Life = Run / Span; // 0 to 1 across the screen
				const float X = Dir > 0.0f ? Run - Length : P.Size.X - Run;
				const float Y0 = 1080.0f * (0.18f + 0.8f * Hash(i * 7 + Pass, 4)); // a new height every pass, more low than high
				const float Slant = (0.04f + 0.1f * Hash(i + Pass, 11)) * (Hash(Pass, i + 13) < 0.5f ? -1.0f : 1.0f);
				const float Waver = 6.0f * (float)FMath::Sin(Now * (3.0f + 2.0f * Hash(i, 12)) + i);
				const float StreakFade = FMath::Clamp(Life * 5.0f, 0.0f, 1.0f) * FMath::Clamp((1.0f - Life) * 5.0f, 0.0f, 1.0f);
				const float Alpha = (0.05f + 0.09f * Hash(i + Pass, 7)) * Strength * StreakFade;
				const float Thick = 1.0f + 2.0f * Hash(i + Pass, 6);
				// Four segments, faint at the tail, densest just behind the head, faint again at the very tip.
				const float Weights[4] = { 0.25f, 0.55f, 1.0f, 0.5f };
				for (int32 s = 0; s < 4; ++s)
				{
					const float A0 = s / 4.0f, A1 = (s + 1) / 4.0f; // along the streak, tail to head
					const float XA = X + (Dir > 0.0f ? A0 : 1.0f - A0) * Length, XB = X + (Dir > 0.0f ? A1 : 1.0f - A1) * Length;
					const float YA = Y0 + Slant * (XA - X) + Waver * A0 * A0, YB = Y0 + Slant * (XB - X) + Waver * A1 * A1;
					P.Lines({ FVector2D(XA, YA) + Lift, FVector2D(XB, YB) + Lift }, FLinearColor(Sand.R, Sand.G, Sand.B, Alpha * Weights[s]), Thick * (0.6f + 0.4f * Weights[s]));
				}
			}
			// Grains on the visor: a dot appears and fades in under half a second, then another elsewhere.
			const int32 Grains = FMath::RoundToInt(44.0f * Strength * (0.3f + 0.7f * Facing) * (0.6f + 0.6f * W.Gust));
			for (int32 i = 0; i < Grains; ++i)
			{
				const float Cycle = (float)FMath::Fmod(Now * (2.0 + Hash(i, 8)), 100000.0) + Hash(i, 9); // grains per second: 2 to 3
				const int32 Id = FMath::FloorToInt(Cycle);
				const float Age = Cycle - Id;
				const FVector2D At(P.Size.X * Hash(i, Id), 1080.0f * Hash(Id, i + 31));
				const float Size = 2.0f + 3.0f * Hash(i + 7, Id);
				P.Box(At + Lift, FVector2D(Size, Size), FLinearColor(Sand.R * 1.2f, Sand.G * 1.2f, Sand.B * 1.2f, 0.55f * (1.0f - Age) * Strength));
			}
		}
		++P.Layer;
		if (const FSlateBrush* Visor = MJStyle::Image(TEXT("H_Visor")))
		{
			P.Image(Lift, P.Size, Visor);
			++P.Layer;
		}
	}

	// Low suit: the edges of the visor tint.
	if (F.Suit <= 25.0f)
	{
		const float Pulse = bMotion ? 0.5f + 0.5f * static_cast<float>(FMath::Sin(Now * 3.0)) : 1.0f;
		const float Alpha = (F.Suit <= 10.0f ? 0.22f : 0.1f) * (0.6f + 0.4f * Pulse);
		P.Box(FVector2D(0, 0), FVector2D(P.Size.X, 26.0f), FLinearColor(0.9f, 0.15f, 0.08f, Alpha));
		P.Box(FVector2D(0, 1080.0f - 26.0f), FVector2D(P.Size.X, 26.0f), FLinearColor(0.9f, 0.15f, 0.08f, Alpha));
	}

	FMJLine Line;
	float LineRatio = 0.0f;
	const bool bSpeaking = GameMode->CurrentLine(Line, LineRatio);

	// ---- Top left: no permanent panel any more (brief 0.64). Only the key to open Garf during the first two minutes.
	// The suit moved to the bottom centre and the objectives to the right (brief 3.3). ----
	const FVector2D Origin(48.0f, 40.0f);
	{
		float LineY = Origin.Y;
		if (F.PlaySeconds < 120.0f && !bPanel)
		{
			const FString CompHint = MJ::TF(TEXT("hud.comp.open"), { MJ::KeyLabel(TEXT("Comp")) }).ToString();
			P.Text(FVector2D(Origin.X, LineY), CompHint, 1, 15.0f, Faded(MJStyle::Dim, FMath::Clamp((120.0f - F.PlaySeconds) / 5.0f, 0.0f, 1.0f)));
			LineY += 28.0f * TS;
		}
	}

	// The radio: the station and the track for a few seconds when it changes, in the cab and on foot.
	{
		FString Caption;
		float CaptionAlpha = 0.0f;
		if (!bPanel && GameMode->RadioCaption(Caption, CaptionAlpha))
		{
				const FVector2D Extent = P.Measure(Caption, 1, 15.0f);
				const bool bInTruck = PC->Mode() == EMJPlayerMode::Truck;
				const FVector2D At(bInTruck ? P.Size.X - 48.0f - Extent.X : (P.Size.X - Extent.X) * 0.5f, bInTruck ? 1080.0f - 62.0f : 1080.0f - 150.0f);
			P.RBox(At - FVector2D(16.0f, 7.0f), Extent + FVector2D(32.0f, 14.0f), 7.0f, FLinearColor(0.0f, 0.0f, 0.0f, 0.4f * CaptionAlpha));
			FMJPainter Q = P;
			++Q.Layer;
			Q.Text(At, Caption, 1, 15.0f, Faded(MJStyle::Ink, CaptionAlpha));
		}
	}

	// The storm (point 10): out in it on foot, away from a shelter, a clear line at the top of the screen.
	if ((GameMode->Weather() == EMJWeather::Approaching || GameMode->Weather() == EMJWeather::Storm) && PC->Mode() == EMJPlayerMode::Foot && PC->GetPawn()
		&& !GameMode->Indoors() && !bPanel)
	{
		const FString Warn = MJ::S(GameMode->Weather() == EMJWeather::Storm ? TEXT("hud.storm.shelter") : TEXT("hud.storm.coming"));
		const FVector2D Extent = P.Measure(Warn, 2, 21.0f);
		const FVector2D At((P.Size.X - Extent.X) * 0.5f, 64.0f);
		P.RBox(At - FVector2D(22.0f, 10.0f), Extent + FVector2D(44.0f, 20.0f), 8.0f, FLinearColor(0.0f, 0.0f, 0.0f, 0.5f));
		FMJPainter Q = P;
		++Q.Layer;
		Q.Text(At, Warn, 2, 21.0f, FLinearColor(0.98f, 0.7f, 0.2f));
	}


	// Guidance: where Garf points, with distance; the on-screen marker follows the "markers" setting.
	// While a gold kit is being placed, the marker is its place, in gold.
	FVector Target;
	FText TargetName;
	FLinearColor MarkColour = MJStyle::Accent;
	bool bGuide = false;
	if (Act == EMJAct::PlacingGold && PC->Placing() >= 0)
	{
		Target = (PC->bPlaceValid ? PC->PlacePoint() : GameMode->BuildLocation(PC->Placing())) + FVector(0, 0, 250.0f);
		TargetName = MJ::T(FString::Printf(TEXT("build.%s"), MJIds::Builds[PC->Placing()].Id));
		MarkColour = MJStyle::GoldSite;
		bGuide = true;
	}
	else
	{
		bGuide = GameMode->Guidance(Target, TargetName);
	}
	if (bGuide)
	{
		FVector Eye;
		FRotator View;
		PC->GetPlayerViewPoint(Eye, View);
		const int32 Metres = FMath::RoundToInt(FVector::Dist(Eye, Target) / 100.0f);
		// The name and the distance are in the Comp window, with the objective (brief 0.64): only the marker shows here.

		if ((Settings->bMarkers || Act == EMJAct::PlacingGold) && !bPanel && Act != EMJAct::Inspecting)
		{
			FVector2D Screen;
			const FVector ToTarget = (Target - Eye).GetSafeNormal();
			const bool bAhead = FVector::DotProduct(ToTarget, View.Vector()) > 0.1f;
			const float PixelScale = P.Geo.Scale * P.U;
			if (bAhead && PC->ProjectWorldLocationToScreen(Target, Screen) && PixelScale > 0.0f)
			{
				FVector2D At = Screen / PixelScale;
				At.X = FMath::Clamp(At.X, 60.0, P.Size.X - 60.0);
				At.Y = FMath::Clamp(At.Y, 60.0, 1020.0);
				P.Lines({ At + FVector2D(0, -11), At + FVector2D(11, 0), At + FVector2D(0, 11), At + FVector2D(-11, 0), At + FVector2D(0, -11) }, MarkColour, 2.0f);
				P.TextCentred(At + FVector2D(0.0f, 16.0f), FString::Printf(TEXT("%d m"), Metres), 1, 15.0f, MarkColour);
			}
			else
			{
				// Behind or off to the side: a chevron on the edge it is closest to.
				const float Side = FVector::DotProduct(ToTarget, View.RotateVector(FVector::RightVector)) >= 0.0f ? 1.0f : -1.0f;
				const FVector2D At(Side > 0.0f ? P.Size.X - 70.0f : 70.0f, 540.0f);
				P.Lines({ At + FVector2D(-8 * Side, -14), At + FVector2D(8 * Side, 0), At + FVector2D(-8 * Side, 14) }, MarkColour, 3.0f);
			}
		}
	}

	// ---- Centre: reticle and prompt ----
	if (!bPanel && (Act == EMJAct::Free || Act == EMJAct::Holding))
	{
		if (PC->Mode() == EMJPlayerMode::Foot)
		{
			P.Box(Centre - FVector2D(1.5f, 1.5f), FVector2D(3.0f, 3.0f), FLinearColor(1, 1, 1, 0.75f));
			// From behind his shoulder the dot alone is lost on the sand: a small ring round it.
			if (PC->ThirdPerson()) { P.Ring(Centre, 7.0f, FLinearColor(1, 1, 1, 0.6f), 1.5f); }
		}
		if (!PC->FocusPrompt.IsEmpty())
		{
			const bool bHold = PC->FocusHold > 0.0f;
			FString Prompt = PC->FocusPrompt.ToString();
			if (PC->bFocusAvailable)
			{
				const TCHAR* Form = !bHold ? TEXT("hud.press") : (Settings->bHoldToggle ? TEXT("hud.press") : TEXT("hud.hold"));
				Prompt = MJ::TF(Form, { MJ::KeyLabel(TEXT("Use")), Prompt }).ToString();
			}
			const FVector2D Extent = P.Measure(Prompt, 1, 21.0f);
			const FVector2D At(Centre.X - Extent.X * 0.5, 650.0);
			P.RBox(At - FVector2D(16.0f, 8.0f), Extent + FVector2D(32.0f, 18.0f), 6.0f, FLinearColor(0, 0, 0, 0.5f));
			++P.Layer;
			P.Text(At, Prompt, 1, 21.0f, PC->bFocusAvailable ? MJStyle::Ink : MJStyle::Dim);
			if (bHold && Act == EMJAct::Holding)
			{
				const float Ratio = FMath::Clamp(PC->HoldProgress / PC->FocusHold, 0.0f, 1.0f);
				Bar(P, FVector2D(Centre.X - 110.0f, At.Y + Extent.Y + 16.0f), 220.0f, Ratio, MJStyle::Accent, 6.0f);
			}
		}
	}

	// Section 43a: at dusk, a Tab key on the left, two thirds of the way up. It blinks until he holds Tab or the time runs out.
	if (!bPanel && PC->Mode() == EMJPlayerMode::Foot && GameMode->App() == EMJApp::Playing && GameMode->LampHint() > 0.0f)
	{
		const float Blink = bMotion ? (0.35f + 0.65f * (0.5f + 0.5f * FMath::Sin(static_cast<float>(Now) * 2.0f * PI / 1.1f))) : 1.0f;
		const FString Key = MJ::KeyLabel(TEXT("Comp"));
		const float KeyW = 78.0f;
		const float KeyH = 52.0f;
		const FVector2D KeyAt(36.0f, P.Size.Y / 3.0f - KeyH * 0.5f);
		P.RBox(KeyAt + FVector2D(3.0f, 4.0f), FVector2D(KeyW, KeyH), 8.0f, FLinearColor(0.0f, 0.0f, 0.0f, 0.45f * Blink));
		P.RBox(KeyAt, FVector2D(KeyW, KeyH), 8.0f, FLinearColor(0.78f, 0.80f, 0.82f, Blink));
		P.RBox(KeyAt + FVector2D(4.0f, 4.0f), FVector2D(KeyW - 8.0f, KeyH - 12.0f), 6.0f, FLinearColor(0.94f, 0.95f, 0.96f, Blink));
		++P.Layer;
		P.TextCentred(KeyAt + FVector2D(KeyW * 0.5f, KeyH * 0.46f), Key, 2, 22.0f, FLinearColor(0.08f, 0.09f, 0.11f, Blink));
	}

	// ---- Truck: speed, then battery, tank and ice. One row each, so the speed never sits on the battery. ----
	if (const AMJTruck* Driven = PC->DrivenTruck())
	{
		FString SourceKey;
		const float Rate = GameMode->TruckChargeRate(&SourceKey);
		const bool bCharging = Rate > 0.3f && !SourceKey.IsEmpty();
		const bool bStatus = Driven->bLimp || bCharging;
		const FString Status = Driven->bLimp ? MJ::S(TEXT("hud.truck.flat")) : (bCharging ? MJ::TF(TEXT("hud.truck.charging"), { MJ::S(SourceKey) }).ToString() : FString());
		const float StatusW = bStatus ? P.Measure(Status, 1, 14.0f).X : 0.0f;
		const float PadX = 14.0f;
		const float PadY = 10.0f;
		const float SpeedH = 30.0f;
		const float LabelH = 18.0f;
		const float BarH = 6.0f;
		const float Gap = 8.0f;
		const float Width = FMath::Clamp(FMath::Max(264.0f, StatusW) + PadX * 2.0f, 292.0f, 380.0f);
		float Height = PadY + SpeedH + Gap + LabelH + 2.0f + BarH + Gap + LabelH + 2.0f + BarH + Gap + LabelH + PadY;
		if (bStatus) { Height += Gap + 16.0f; }
		// The radio caption, while driving, is pinned at design y 1018 (1080 - 62). The gauges end above that strip.
		const float Bottom = 1000.0f;
		const float Left = P.Size.X - 28.0f - Width;
		const float Top = Bottom - Height;
		const float Inner = Width - PadX * 2.0f;
		const float TextLeft = Left + PadX;
		P.RBox(FVector2D(Left, Top), FVector2D(Width, Height), 8.0f, FLinearColor(0.02f, 0.02f, 0.02f, 0.46f));
		++P.Layer;
		float Y = Top + PadY;
		const FString Speed = FString::Printf(TEXT("%d km/h"), FMath::RoundToInt(FMath::Abs(Driven->SpeedMs()) * 3.6f));
		P.Text(FVector2D(Left + Width - PadX - P.Measure(Speed, 2, 26.0f).X, Y), Speed, 2, 26.0f, MJStyle::Ink);
		Y += SpeedH + Gap;
		const FLinearColor ChargeColour = MJStyle::BatteryColour(F.TruckCharge);
		const FString Charge = MJStyle::PercentText(F.TruckCharge);
		P.Text(FVector2D(TextLeft, Y), MJ::S(TEXT("hud.truck.battery")), 1, 14.0f, MJStyle::Dim);
		P.Text(FVector2D(Left + Width - PadX - P.Measure(Charge, 2, 16.0f).X, Y - 1.0f), Charge, 2, 16.0f, ChargeColour);
		Y += LabelH + 2.0f;
		Bar(P, FVector2D(TextLeft, Y), Inner, F.TruckCharge / 100.0f, ChargeColour, BarH);
		Y += BarH + Gap;
		const FString Tank = MJStyle::TankText(F.TrailerFuel, MJIds::TrailerTank);
		P.Text(FVector2D(TextLeft, Y), MJ::S(TEXT("hud.truck.tank.label")), 1, 14.0f, MJStyle::Dim);
		P.Text(FVector2D(Left + Width - PadX - P.Measure(Tank, 2, 16.0f).X, Y - 1.0f), Tank, 2, 16.0f, MJStyle::Ink);
		Y += LabelH + 2.0f;
		Bar(P, FVector2D(TextLeft, Y), Inner, MJIds::TrailerTank > 0.0f ? F.TrailerFuel / MJIds::TrailerTank : 0.0f, MJStyle::Accent, BarH);
		Y += BarH + Gap;
		const FString Ice = MJStyle::TankText(F.TruckIce, MJIds::TruckIceRoom);
		P.Text(FVector2D(TextLeft, Y), MJ::S(TEXT("hud.truck.ice.label")), 1, 14.0f, MJStyle::Dim);
		P.Text(FVector2D(Left + Width - PadX - P.Measure(Ice, 2, 16.0f).X, Y - 1.0f), Ice, 2, 16.0f, FLinearColor(0.62f, 0.82f, 1.0f));
		if (bStatus)
		{
			Y += LabelH + Gap;
			P.Text(FVector2D(TextLeft, Y), Status, 1, 14.0f, Driven->bLimp ? MJStyle::Bad : MJStyle::Dim);
		}
	}
	else if (!bPanel && Act == EMJAct::Free && GameMode->CarriedKit() >= 0)
	{
		// A kit in hand: how to put it down.
		const FString Hint = MJ::TF(TEXT("hud.deploy"), { MJ::KeyLabel(TEXT("Deploy")) }).ToString();
		const FVector2D Extent = P.Measure(Hint, 1, 17.0f);
		P.RBox(FVector2D(P.Size.X - Extent.X - 96.0f, 944.0f), Extent + FVector2D(28.0f, 16.0f), 6.0f, FLinearColor(0, 0, 0, 0.45f));
		++P.Layer;
		P.Text(FVector2D(P.Size.X - Extent.X - 82.0f, 951.0f), Hint, 1, 17.0f, MJStyle::BlueSite);
	}

	// ---- The hose: a gauge while fuel flows, then a short result once it stops. ----
	// TickOps moves 6 units a second. The seconds on screen use that same rate.
	{
		static EMJFuel SeenFuel = EMJFuel::Idle;
		static bool bFuelInit = false;
		static double HoseUntil = -1.0;
		static FString HoseNote;
		static FLinearColor HoseColour = MJStyle::Ink;
		const EMJFuel NowFuel = GameMode->Fuel();
		if (!bFuelInit)
		{
			bFuelInit = true;
			SeenFuel = NowFuel;
		}
		else if (SeenFuel != EMJFuel::Idle && NowFuel == EMJFuel::Idle)
		{
			const bool bWasFilling = SeenFuel == EMJFuel::Filling;
			const AMJTruck* FuelCab = GameMode->GetTruck();
			if (bWasFilling)
			{
				float NearDist = 1.0e12f;
				float NearFuel = 0.0f;
				bool bFoundPlant = false;
				for (int32 i = 0; i < 2; ++i)
				{
					const AMJThing* Plant = GameMode->Thing(*FString::Printf(TEXT("Refinery%d"), i + 1));
					if (!Plant || !FuelCab) { continue; }
					const float Dist = FVector::Dist2D(FuelCab->GetActorLocation(), Plant->GetActorLocation());
					if (Dist < NearDist) { NearDist = Dist; NearFuel = F.RefineryFuel[i]; bFoundPlant = true; }
				}
				const bool bFull = F.TrailerFuel >= MJIds::TrailerTank - 0.5f;
				const bool bEmpty = bFoundPlant && NearFuel <= 0.05f;
				const bool bFar = !FuelCab || NearDist > 2600.0f;
				if (bFull) { HoseNote = MJ::S(TEXT("hud.fuel.done.full")); HoseColour = MJStyle::Good; }
				else if (bEmpty) { HoseNote = MJ::S(TEXT("hud.fuel.done.empty")); HoseColour = MJStyle::Bad; }
				else if (bFar) { HoseNote = MJ::S(TEXT("hud.fuel.done.far")); HoseColour = MJStyle::Warn; }
				else { HoseNote = MJ::S(TEXT("hud.fuel.done.far")); HoseColour = MJStyle::Warn; }
			}
			else
			{
				const bool bShip = F.bRefuelled || F.ShipFuel >= MJIds::ShipTank - 0.5f;
				const bool bTank = F.TrailerFuel <= 0.05f;
				const bool bFar = !FuelCab || FVector::Dist2D(FuelCab->GetActorLocation(), GameMode->ShipPort()) > 2600.0f;
				if (bShip) { HoseNote = MJ::S(TEXT("hud.fuel.done.ship")); HoseColour = MJStyle::Good; }
				else if (bTank) { HoseNote = MJ::S(TEXT("hud.fuel.done.more")); HoseColour = MJStyle::Ink; }
				else if (bFar) { HoseNote = MJ::S(TEXT("hud.fuel.done.far")); HoseColour = MJStyle::Warn; }
				else { HoseNote = MJ::S(TEXT("hud.fuel.done.more")); HoseColour = MJStyle::Ink; }
			}
			HoseUntil = FPlatformTime::Seconds() + 4.5;
			SeenFuel = NowFuel;
		}
		else
		{
			SeenFuel = NowFuel;
		}

		if (!bPanel && NowFuel != EMJFuel::Idle)
		{
			const bool bFilling = NowFuel == EMJFuel::Filling;
			const float Have = bFilling ? F.TrailerFuel : F.ShipFuel;
			const float Room = bFilling ? MJIds::TrailerTank : MJIds::ShipTank;
			float Left = FMath::Max(0.0f, Room - Have);
			if (bFilling)
			{
				float Best = 1.0e12f;
				float PlantFuel = 0.0f;
				const AMJTruck* HoseCab = GameMode->GetTruck();
				for (int32 i = 0; i < 2; ++i)
				{
					const AMJThing* Plant = GameMode->Thing(*FString::Printf(TEXT("Refinery%d"), i + 1));
					if (!Plant) { continue; }
					const float Dist = HoseCab ? FVector::Dist2D(HoseCab->GetActorLocation(), Plant->GetActorLocation()) : 0.0f;
					if (Dist < Best) { Best = Dist; PlantFuel = F.RefineryFuel[i]; }
				}
				Left = FMath::Max(0.0f, FMath::Min(PlantFuel, Room - Have));
			}
			else
			{
				Left = FMath::Max(0.0f, FMath::Min(F.TrailerFuel, Room - Have));
			}
			const int32 HosePct = MJStyle::TankPercent(Have, Room);
			const int32 Sec = FMath::Max(0, FMath::CeilToInt(Left / 6.0f));
			const FString Title = MJ::S(bFilling ? TEXT("hud.fuel.filling") : TEXT("hud.fuel.pumping"));
			const FString PctText = FString::Printf(TEXT("%d%%"), HosePct);
			const FString Amount = MJStyle::TankText(Have, Room);
			const FString Time = MJ::TF(TEXT("hud.fuel.seconds"), { FString::FromInt(Sec) }).ToString();
			const float BoxW = 460.0f;
			const float BoxH = 86.0f;
			const FVector2D GaugeOrigin(Centre.X - BoxW * 0.5f, 708.0f);
			P.RBox(GaugeOrigin, FVector2D(BoxW, BoxH), 8.0f, FLinearColor(0, 0, 0, 0.5f));
			++P.Layer;
			P.Text(GaugeOrigin + FVector2D(16.0f, 10.0f), Title, 1, 16.0f, MJStyle::Dim);
			P.Text(GaugeOrigin + FVector2D(BoxW - 16.0f - P.Measure(PctText, 2, 22.0f).X, 8.0f), PctText, 2, 22.0f, MJStyle::Ink);
			P.Text(GaugeOrigin + FVector2D(16.0f, 36.0f), Amount, 1, 15.0f, MJStyle::Ink);
			P.Text(GaugeOrigin + FVector2D(BoxW - 16.0f - P.Measure(Time, 1, 15.0f).X, 36.0f), Time, 1, 15.0f, MJStyle::Accent);
			Bar(P, GaugeOrigin + FVector2D(16.0f, 64.0f), BoxW - 32.0f, Room > 0.0f ? Have / Room : 0.0f, MJStyle::Accent, 8.0f);
		}
		else if (!bPanel && !HoseNote.IsEmpty() && FPlatformTime::Seconds() < HoseUntil)
		{
			const FVector2D Extent = P.Measure(HoseNote, 2, 20.0f);
			const FVector2D NoteOrigin(Centre.X - Extent.X * 0.5f - 18.0f, 708.0f);
			P.RBox(NoteOrigin, Extent + FVector2D(36.0f, 22.0f), 8.0f, FLinearColor(0, 0, 0, 0.5f));
			++P.Layer;
			P.Text(NoteOrigin + FVector2D(18.0f, 8.0f), HoseNote, 2, 20.0f, HoseColour);
		}
	}

	// ---- Who speaks: top right, a face and the words. With the Comp window open, the window shows it instead. ----
	float RightTop = 52.0f; // the objectives start here, or under the speaker
	if (bSpeaking && !bPanel)
	{
		const bool bAwait = LineRatio < 0.0f;
		const float FontSize = Settings->SubtitleSize == 0 ? 17.0f : (Settings->SubtitleSize == 2 ? 24.0f : 20.0f);
		const float Width = 560.0f * FMath::Max(1.0f, TS * (FontSize / 20.0f) * 0.92f);
		const float Face = 104.0f;
		const float TextWidth = Width - Face - 46.0f;
		const FString Words = Line.Text.ToString();
		const bool bWords = Settings->bSubtitles || bAwait;
		const float WordsHeight = bWords ? P.Wrap(Words, TextWidth, 1, FontSize).Num() * FontSize * 1.38f * TS : 0.0f;
		const float Height = FMath::Max(Face + 24.0f, 58.0f + WordsHeight + (bAwait ? 44.0f : 10.0f));
		const FVector2D Box(P.Size.X - Width - 44.0f, 36.0f);
		RightTop = Box.Y + Height + 26.0f;
		const FLinearColor Colour = WhoColour(Line.Who);
		P.RBox(Box, FVector2D(Width, Height), 10.0f, FLinearColor(0.02f, 0.02f, 0.025f, Settings->bSubtitleBackground ? 0.8f : 0.38f));
		P.Box(Box + FVector2D(0.0f, 10.0f), FVector2D(3.0f, Height - 20.0f), Colour);
		++P.Layer;
		MJPaintFace(P, Line.Who, Box + FVector2D(14.0f, 12.0f), Face, Now, bMotion, !bAwait);
		P.Layer += 4;
		const float TextX = Box.X + Face + 30.0f;
		P.Text(FVector2D(TextX, Box.Y + 10.0f), MJ::S(TEXT("who.") + Line.Who.ToString()), 2, 20.0f, Colour);
		MJPaintChannel(P, Line.Who, FVector2D(TextX + P.Measure(MJ::S(TEXT("who.") + Line.Who.ToString()), 2, 20.0f).X + 14.0f, Box.Y + 17.0f), Now, bMotion && !bAwait);
		if (bWords)
		{
			// The words arrive as they are said.
			const int32 Shown = bAwait ? Words.Len() : FMath::Clamp(FMath::CeilToInt(Words.Len() * FMath::Min(1.0f, LineRatio * 2.6f + 0.02f)), 0, Words.Len());
			const FString Part = bMotion ? Words.Left(Shown) : Words;
			P.Wrapped(FVector2D(TextX, Box.Y + 42.0f), TextWidth, Part, 1, FontSize, bAwait ? Faded(MJStyle::Ink, 0.55f) : MJStyle::Ink);
		}
		if (bAwait)
		{
			// Elias's turn: the line waits for the player.
			const float Pulse = bMotion ? 0.6f + 0.4f * static_cast<float>(FMath::Sin(Now * 5.0)) : 1.0f;
			const FString Prompt = MJ::TF(TEXT("hud.reply"), { MJ::KeyLabel(TEXT("Reply")) }).ToString();
			P.Text(FVector2D(TextX, Box.Y + Height - 34.0f), Prompt, 2, 17.0f, Faded(MJStyle::Accent, Pulse));
		}
	}

	// ---- Section 40a(3): the O2 bar. Hidden above 95 percent, fades in toward 75; a round-ended bar with "O2" at its
	// centre, no percentage, that empties from both ends toward the centre. Hidden in the truck. At 50 percent the whole bar
	// flashes red once; at 25 percent it flashes every 3 s, then faster and faster to the end. ----
	if (!bPanel && PC->Mode() == EMJPlayerMode::Foot)
	{
		const float Suit = F.Suit;
		const float Show = FMath::Clamp((95.0f - Suit) / 20.0f, 0.0f, 1.0f);
		const double RealNow = GetWorld()->GetRealTimeSeconds();
		static float PrevSuit = 100.0f;
		static double FlashAt = -10.0;
		if (PrevSuit > 50.0f && Suit <= 50.0f) { FlashAt = RealNow; }
		PrevSuit = Suit;
		if (Suit <= 25.0f)
		{
			// The period falls from 3 s (at 25) to half a second (empty).
			const double Period = FMath::Lerp(0.5, 3.0, FMath::Clamp(Suit / 25.0f, 0.0f, 1.0f));
			if (RealNow - FlashAt >= Period) { FlashAt = RealNow; }
		}
		const bool bFlash = bMotion ? (RealNow - FlashAt) < 0.28 : false;
		if (Show > 0.0f)
		{
			const FLinearColor Colour = bFlash ? MJStyle::Bad : SuitColour(Suit);
			const float BarW = 260.0f, BarH = 22.0f;
			const float Y = 1080.0f - 62.0f;
			const float X = Centre.X - BarW * 0.5f;
			FMJPainter Q = P;
			Q.RBox(FVector2D(X - 2.0f, Y - 2.0f), FVector2D(BarW + 4.0f, BarH + 4.0f), (BarH + 4.0f) * 0.5f, FLinearColor(0, 0, 0, 0.45f * Show));
			Q.RBox(FVector2D(X, Y), FVector2D(BarW, BarH), BarH * 0.5f, bFlash ? FLinearColor(Colour.R, Colour.G, Colour.B, 0.55f * Show) : FLinearColor(1, 1, 1, 0.14f * Show));
			const float FillW = FMath::Max(BarH, BarW * FMath::Clamp(Suit / 100.0f, 0.0f, 1.0f));
			if (Suit > 0.5f) { Q.RBox(FVector2D(Centre.X - FillW * 0.5f, Y), FVector2D(FillW, BarH), BarH * 0.5f, Faded(Colour, 0.9f * Show)); }
			Q.TextCentred(FVector2D(Centre.X, Y + BarH * 0.5f - 9.0f), TEXT("O2"), 3, 16.0f, FLinearColor(0.02f, 0.02f, 0.02f, 0.95f * Show));
			if (F.bSuitAlarm)
			{
				const bool bBlink = !F.bSuitLeak || !bMotion || FMath::Frac(RealNow * 1.2) < 0.7;
				const FString Warn = MJ::S(F.bSuitLeak ? TEXT("hud.suit.leak") : TEXT("hud.suit.alarm"));
				if (bBlink) { Q.TextCentred(FVector2D(Centre.X, Y - 28.0f), Warn, 3, 17.0f, F.bSuitLeak ? MJStyle::Bad : FLinearColor(0.98f, 0.7f, 0.2f)); }
			}
		}
	}

	// Section 40a(4) stands: the missions live in the Comp. R9 aligned the list's counts in case it comes back.
	constexpr bool bMissionList = false;
	if (bMissionList && !bPanel && Act != EMJAct::Inspecting && (PC->Mode() == EMJPlayerMode::Foot || PC->Mode() == EMJPlayerMode::Truck))
	{
		TArray<FMJObjectiveLine> Lines;
		GameMode->ObjectiveLines(Lines);
		if (Lines.Num() > 0)
		{
			const float Width = 400.0f;
			const float Left = P.Size.X - 48.0f - Width;
			float Y = RightTop;
			FMJPainter Q = P;
			auto Shadowed = [&Q](FVector2D At, const FString& Text, float Size, const FLinearColor& Colour)
			{
				Q.Text(At + FVector2D(1.5f, 1.5f), Text, 3, Size, FLinearColor(0, 0, 0, 0.6f * Colour.A));
				Q.Text(At, Text, 3, Size, Colour);
			};
			// The header: a short accent rule and the word, spaced.
			Q.Box(FVector2D(Left, Y + 9.0f), FVector2D(18.0f, 2.0f), MJStyle::Accent);
			Shadowed(FVector2D(Left + 28.0f, Y), MJ::S(TEXT("hud.obj.header")), 15.0f, Faded(MJStyle::Accent, 0.95f));
			Y += 30.0f * TS;
			bool bAlso = false;
			for (const FMJObjectiveLine& Item : Lines)
			{
				const bool bOptional = Item.Kind == FMJObjectiveLine::EKind::Open || Item.Kind == FMJObjectiveLine::EKind::Done;
				if (bOptional && !bAlso)
				{
					bAlso = true;
					Y += 10.0f * TS;
					Shadowed(FVector2D(Left, Y), MJ::S(TEXT("hud.obj.also")), 12.5f, Faded(MJStyle::Dim, 0.9f));
					Y += 22.0f * TS;
				}
				switch (Item.Kind)
				{
				case FMJObjectiveLine::EKind::Now:
				{
					// Now: an accent chevron, the words large, its numbers under it.
					const FVector2D Tip(Left + 9.0f, Y + 12.0f);
					Q.Lines({ Tip + FVector2D(-7.0f, -7.0f), Tip, Tip + FVector2D(-7.0f, 7.0f) }, MJStyle::Accent, 2.5f);
					Shadowed(FVector2D(Left + 22.0f, Y), Item.Text, 21.0f, MJStyle::Ink);
					Y += 30.0f * TS;
					if (!Item.Detail.IsEmpty())
					{
						for (const FString& Part : Q.Wrap(Item.Detail, Width - 22.0f, 3, 15.0f))
						{
							Shadowed(FVector2D(Left + 22.0f, Y), Part, 15.0f, Faded(MJStyle::Ink, 0.72f));
							Y += 21.0f * TS;
						}
					}
					Y += 8.0f * TS;
					break;
				}
				case FMJObjectiveLine::EKind::Next:
					// Then: a thin dash, the words smaller and quieter.
					Q.Box(FVector2D(Left + 4.0f, Y + 10.0f), FVector2D(9.0f, 2.0f), Faded(MJStyle::Ink, 0.5f));
					Shadowed(FVector2D(Left + 22.0f, Y), Item.Text, 17.0f, Faded(MJStyle::Ink, 0.7f));
					Y += 26.0f * TS;
					break;
				default:
				{
					// What else counts: an empty box, or a filled one with a tick; the count at the right edge.
					const bool bDone = Item.Kind == FMJObjectiveLine::EKind::Done;
					const FVector2D Mark(Left + 3.0f, Y + 4.0f);
					const FLinearColor BoxColour = bDone ? MJStyle::Good : Faded(MJStyle::Ink, 0.55f);
					Q.Lines({ Mark, Mark + FVector2D(11.0f, 0.0f), Mark + FVector2D(11.0f, 11.0f), Mark + FVector2D(0.0f, 11.0f), Mark }, BoxColour, 1.5f);
					if (bDone) { Q.Lines({ Mark + FVector2D(2.5f, 5.5f), Mark + FVector2D(5.0f, 8.5f), Mark + FVector2D(9.5f, 2.5f) }, MJStyle::Good, 2.0f); }
					const FLinearColor TextColour = bDone ? Faded(MJStyle::Ink, 0.45f) : Faded(MJStyle::Ink, 0.78f);
					Shadowed(FVector2D(Left + 22.0f, Y), Item.Text, 15.5f, TextColour);
					const float CountW = Q.Measure(Item.Detail, 3, 15.5f).X;
					const float CountRoom = Width - 22.0f;
					if (CountW <= CountRoom * 0.55f)
					{
						Shadowed(FVector2D(Left + Width - CountW, Y), Item.Detail, 15.5f, bDone ? Faded(MJStyle::Good, 0.8f) : TextColour);
						Y += 23.0f * TS;
					}
					else
					{
						// A gear line carries the missing names: wrap it under the title so it does not sit on the words.
						Y += 20.0f * TS;
						for (const FString& GearPart : Q.Wrap(Item.Detail, CountRoom, 3, 14.0f))
						{
							Shadowed(FVector2D(Left + 22.0f, Y), GearPart, 14.0f, TextColour);
							Y += 18.0f * TS;
						}
						Y += 4.0f * TS;
					}
					break;
				}
				}
			}
		}
	}

	// ---- The card of an object, or of the kits of a pile ----
	if (Act == EMJAct::Inspecting && PC->Cards.IsValidIndex(PC->CardIndex))
	{
		const FMJCard& Card = PC->Cards[PC->CardIndex];
		const float In = bMotion ? FMath::InterpEaseOut(0.0f, 1.0f, FMath::Clamp(PC->ActAge / 0.28f, 0.0f, 1.0f), 2.5f) : 1.0f;
		const float Width = 880.0f, Height = 440.0f;
		const FVector2D Box(Centre.X - Width * 0.5f, 540.0f - Height * 0.5f + (1.0f - In) * 40.0f);
		P.Box(FVector2D::ZeroVector, P.Size, FLinearColor(0.0f, 0.0f, 0.0f, 0.32f * In));
		++P.Layer;
		P.RBox(Box, FVector2D(Width, Height), 14.0f, Faded(FLinearColor(0.012f, 0.011f, 0.011f, 0.96f), In));
		P.RBox(Box, FVector2D(390.0f, Height), 14.0f, Faded(FLinearColor(0.035f, 0.031f, 0.029f, 1.0f), In));
		++P.Layer;
		// The object itself, large, turning slightly as if held up to the visor.
		const float Sway = bMotion ? static_cast<float>(FMath::Sin(Now * 1.3)) * 5.0f : 0.0f;
		const float Grow = 0.86f + 0.14f * In;
		const float Picture = 350.0f * Grow;
		P.Image(Box + FVector2D(195.0f - Picture * 0.5f + Sway, Height * 0.5f - Picture * 0.5f), FVector2D(Picture, Picture), MJStyle::Image(Card.Icon), FLinearColor(1, 1, 1, In));
		++P.Layer;
		const float X = Box.X + 430.0f;
		float Y = Box.Y + 40.0f;
		P.Box(FVector2D(X, Y + 6.0f), FVector2D(26.0f, 3.0f), Card.Build >= 0 ? MJStyle::GoldSite : MJStyle::Accent);
		P.Text(FVector2D(X + 38.0f, Y - 6.0f), MJ::S(Card.Build >= 0 ? TEXT("card.kind.kit") : TEXT("card.kind.item")), 1, 15.0f, Faded(Card.Build >= 0 ? MJStyle::GoldSite : MJStyle::Accent, In));
		Y += 26.0f;
		P.Text(FVector2D(X, Y), Card.Name.ToString(), 2, 36.0f, Faded(MJStyle::Ink, In));
		Y += 58.0f * TS;
		Y += P.Wrapped(FVector2D(X, Y), Width - 470.0f, Card.Text.ToString(), 0, 19.0f, Faded(MJStyle::Ink, 0.86f * In)) + 16.0f;
		P.Wrapped(FVector2D(X, Y), Width - 470.0f, Card.Detail.ToString(), 1, 16.5f, Faded(Card.Build >= 0 ? MJStyle::GoldSite : MJStyle::Dim, In));
		// What confirming does, and the way out.
		const float FootY = Box.Y + Height - 62.0f;
		const FString Do = Card.bEnabled ? MJ::TF(TEXT("hud.press"), { MJ::KeyLabel(TEXT("Use")), Card.Action.ToString() }).ToString() : Card.Detail.ToString();
		P.RBox(FVector2D(X - 6.0f, FootY - 8.0f), P.Measure(Do, 2, 21.0f) + FVector2D(28.0f, 18.0f), 6.0f, Card.bEnabled ? Faded(MJStyle::Accent, 0.9f * In) : FLinearColor(1, 1, 1, 0.06f));
		++P.Layer;
		P.Text(FVector2D(X + 8.0f, FootY), Do, 2, 21.0f, Card.bEnabled ? FLinearColor(0.05f, 0.03f, 0.02f, In) : Faded(MJStyle::Dim, In));
		const FString Leave = MJ::TF(TEXT("card.leave"), { MJ::KeyLabel(TEXT("Pause")) }).ToString();
		P.Text(FVector2D(Box.X + Width - 30.0f - P.Measure(Leave, 0, 15.0f).X, FootY + 6.0f), Leave, 0, 15.0f, Faded(MJStyle::Dim, In));
		if (PC->Cards.Num() > 1)
		{
			// Several kits in the pile: one card each.
			const FString Count = FString::Printf(TEXT("‹  %d / %d  ›"), PC->CardIndex + 1, PC->Cards.Num());
			P.TextCentred(FVector2D(Box.X + 195.0f, Box.Y + Height - 44.0f), Count, 1, 17.0f, Faded(MJStyle::Ink, In));
			for (int32 i = 0; i < PC->Cards.Num(); ++i)
			{
				const bool bThis = i == PC->CardIndex;
				P.Box(FVector2D(Box.X + 195.0f - PC->Cards.Num() * 9.0f + i * 18.0f, Box.Y + 22.0f), FVector2D(12.0f, 3.0f), bThis ? MJStyle::Ink : FLinearColor(1, 1, 1, 0.25f));
			}
		}
	}

	// ---- Placing: what to do, in the colour of the placement ----
	if (PC->Placing() >= 0 && !bPanel)
	{
		const bool bGold = Act == EMJAct::PlacingGold;
		const FLinearColor Colour = bGold ? MJStyle::GoldSite : (PC->bPlaceValid ? MJStyle::BlueSite : MJStyle::Bad);
		const FString Name = MJ::S(FString::Printf(TEXT("build.%s"), MJIds::Builds[PC->Placing()].Id));
		const FString Title = MJ::TF(bGold ? TEXT("place.gold.title") : TEXT("place.blue.title"), { Name }).ToString();
		const FString Keys = bGold
			? MJ::TF(TEXT("place.gold.keys"), { EKeys::LeftMouseButton.GetDisplayName().ToString(), MJ::KeyLabel(TEXT("Pause")) }).ToString()
			: MJ::TF(PC->bPlaceValid ? TEXT("place.blue.keys") : TEXT("place.blue.bad"), { EKeys::LeftMouseButton.GetDisplayName().ToString(), MJ::KeyLabel(TEXT("Reply")) + TEXT(" + ") + EKeys::MouseWheelAxis.GetDisplayName().ToString(), MJ::KeyLabel(TEXT("Pause")) }).ToString();
		const float Width = FMath::Max(P.Measure(Title, 2, 22.0f).X, P.Measure(Keys, 1, 17.0f).X) + 64.0f;
		const FVector2D Box(Centre.X - Width * 0.5f, 842.0f);
		P.RBox(Box, FVector2D(Width, 84.0f), 8.0f, FLinearColor(0.02f, 0.02f, 0.02f, 0.62f));
		P.Box(Box + FVector2D(0.0f, 8.0f), FVector2D(4.0f, 68.0f), Colour);
		++P.Layer;
		P.TextCentred(FVector2D(Centre.X, Box.Y + 10.0f), Title, 2, 22.0f, Colour);
		P.TextCentred(FVector2D(Centre.X, Box.Y + 46.0f), Keys, 1, 17.0f, MJStyle::Ink);
		if (!bGold)
		{
			// The pale-blue pointer.
			P.Ring(Centre, 9.0f, Colour, 2.0f);
			P.Box(Centre - FVector2D(1.5f, 1.5f), FVector2D(3.0f, 3.0f), Colour);
		}
	}

	if (MJMap::IsOpen())
	{
		MJMap::Paint(P, GameMode->GetWorld());
	}
}

void AMJHUD::PaintCineLine(FMJPainter& P) const
{
	// A cinematic has no HUD: who speaks and what, at the bottom, like a film's subtitles.
	const UMJUserSettings* Settings = UMJUserSettings::Get();
	if (CineText.IsEmpty() || !Settings || !Settings->bSubtitles)
	{
		return;
	}
	const float Size = (Settings->SubtitleSize == 0 ? 22.0f : (Settings->SubtitleSize == 2 ? 30.0f : 26.0f));
	const FString Name = MJ::S(TEXT("who.") + CineWho.ToString());
	const FString Words = CineText.ToString();
	const float NameWidth = P.Measure(Name + TEXT("  "), 2, Size).X;
	const float Width = NameWidth + P.Measure(Words, 1, Size).X;
	const FVector2D At((P.Size.X - Width) * 0.5f, P.Size.Y - 150.0f);
	if (Settings->bSubtitleBackground)
	{
		P.RBox(At - FVector2D(22.0f, 12.0f), FVector2D(Width + 44.0f, Size * 1.45f * P.TextScale + 24.0f), 8.0f, FLinearColor(0.02f, 0.02f, 0.025f, 0.7f));
	}
	++P.Layer;
	P.Text(At, Name, 2, Size, WhoColour(CineWho));
	P.Text(At + FVector2D(NameWidth, 0.0f), Words, 1, Size, MJStyle::Ink);
}

void AMJHUD::PaintHandoff(FMJPainter& P) const
{
	// Development only: three small bursts of sparks and "your turn", for four seconds, then nothing.
	if (HandoffStart <= 0.0)
	{
		return;
	}
	const float Age = (float)(FPlatformTime::Seconds() - HandoffStart);
	const float Life = 4.2f;
	if (Age > Life)
	{
		return;
	}
	struct FBurst { FVector2D At; float Start; FLinearColor Colour; int32 Seed; };
	const FBurst Bursts[] = {
		{ FVector2D(P.Size.X * 0.38f, 330.0f), 0.0f, MJStyle::Accent, 11 },
		{ FVector2D(P.Size.X * 0.62f, 280.0f), 0.35f, FLinearColor(0.62f, 0.82f, 1.0f), 23 },
		{ FVector2D(P.Size.X * 0.50f, 400.0f), 0.7f, FLinearColor(1.0f, 0.95f, 0.8f), 37 },
	};
	for (const FBurst& B : Bursts)
	{
		const float T = Age - B.Start;
		if (T < 0.0f || T > 2.2f)
		{
			continue;
		}
		FRandomStream Random(B.Seed);
		const float Glow = FMath::Clamp(1.0f - (T - 1.0f) / 1.2f, 0.0f, 1.0f);
		for (int32 i = 0; i < 34; ++i)
		{
			const float Angle = 2.0f * PI * i / 34.0f + Random.FRandRange(-0.08f, 0.08f);
			const float Speed = Random.FRandRange(150.0f, 260.0f);
			const float Ease = 1.0f - FMath::Exp(-3.2f * T);                 // fast out, then slowing
			const FVector2D Pos = B.At + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Speed * Ease + FVector2D(0.0f, 45.0f * T * T); // and falling
			const float Size = FMath::Lerp(5.0f, 2.0f, FMath::Clamp(T / 2.0f, 0.0f, 1.0f));
			const FLinearColor C(B.Colour.R, B.Colour.G, B.Colour.B, Glow * Random.FRandRange(0.6f, 1.0f));
			P.Box(Pos - FVector2D(Size * 0.5f, Size * 0.5f), FVector2D(Size, Size), C);
		}
		if (T < 0.15f)
		{
			P.Ring(B.At, 10.0f + 120.0f * T, FLinearColor(B.Colour.R, B.Colour.G, B.Colour.B, 0.8f), 2.0f);
		}
	}
	++P.Layer;
	const float TextAlpha = FMath::Clamp(Age / 0.4f, 0.0f, 1.0f) * FMath::Clamp((Life - Age) / 0.8f, 0.0f, 1.0f);
	const FString Words = MJ::S(TEXT("dev.handoff"));
	const FVector2D Extent = P.Measure(Words, 2, 34.0f);
	const FVector2D Centre(P.Size.X * 0.5f, 520.0f);
	P.RBox(Centre - FVector2D(Extent.X * 0.5f + 28.0f, 14.0f), FVector2D(Extent.X + 56.0f, Extent.Y + 28.0f), 10.0f, FLinearColor(0.02f, 0.02f, 0.025f, 0.6f * TextAlpha));
	++P.Layer;
	P.TextCentred(FVector2D(Centre.X, Centre.Y), Words, 2, 34.0f, FLinearColor(MJStyle::Ink.R, MJStyle::Ink.G, MJStyle::Ink.B, TextAlpha));
}
