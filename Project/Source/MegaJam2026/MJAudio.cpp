#include "MJAudio.h"
#include "MJCore.h"
#include "MJUserSettings.h"
#include "Components/AudioComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundWaveProcedural.h"
#include "Sound/SoundSubmix.h"
#include "SubmixEffects/AudioMixerSubmixEffectReverb.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

namespace
{
	const TCHAR* ListenName(EMJListen State)
	{
		switch (State)
		{
		case EMJListen::Free: return TEXT("Free");
		case EMJListen::Helmet: return TEXT("Helmet");
		case EMJListen::ThirdPerson: return TEXT("ThirdPerson");
		case EMJListen::Cab: return TEXT("Cab");
		case EMJListen::CabVisorOpen: return TEXT("CabVisorOpen");
		default: return TEXT("?");
		}
	}

	// Development: mj.Listen <0..4> forces a listening state (to hear the cab with the visor open, which the game has no state for yet).
	FAutoConsoleCommandWithWorldAndArgs GListenCommand(
		TEXT("mj.Listen"),
		TEXT("Force the listening state: 0 Free, 1 Helmet, 2 ThirdPerson, 3 Cab, 4 CabVisorOpen."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			UMJAudio* Audio = World ? World->GetSubsystem<UMJAudio>() : nullptr;
			if (Audio && Args.Num() > 0)
			{
				Audio->SetListen((EMJListen)FMath::Clamp(FCString::Atoi(*Args[0]), 0, (int32)EMJListen::Count - 1));
			}
		}));

	float BlendLog(float From, float To, float DeltaSeconds, float Speed)
	{
		return FMath::Exp(FMath::FInterpTo(FMath::Loge(From), FMath::Loge(To), DeltaSeconds, Speed));
	}

	// A regulator, not lungs: a valve click and pressurised air in, a short lower purge out. The pace lives in the caller.
	void QueueRegulator(USoundWaveProcedural* Wave, bool bInhale)
	{
		const int32 Rate = 22050;
		const float Seconds = bInhale ? 0.45f : 0.28f;
		const int32 Count = FMath::Max(1, FMath::RoundToInt(static_cast<float>(Rate) * Seconds));
		TArray<uint8> Bytes;
		Bytes.SetNumUninitialized(Count * static_cast<int32>(sizeof(int16)));
		int16* Pcm = reinterpret_cast<int16*>(Bytes.GetData());
		uint32 Seed = bInhale ? 0x51F31u : 0xA91C7u;
		float Low = 0.0f;
		for (int32 i = 0; i < Count; ++i)
		{
			Seed = Seed * 1664525u + 1013904223u;
			const float Noise = (static_cast<int32>(Seed >> 16) & 0xFFFF) / 32768.0f - 1.0f;
			const float T = static_cast<float>(i) / static_cast<float>(Rate);
			float Sample = 0.0f;
			if (bInhale)
			{
				const float Click = T < 0.014f ? FMath::Sin(T * 2100.0f * 2.0f * PI) * FMath::Exp(-T * 320.0f) * 0.42f : 0.0f;
				Low += 0.16f * (Noise - Low);
				const float Air = (Noise - Low) * 0.55f;
				const float Env = FMath::Clamp(T / 0.035f, 0.0f, 1.0f) * FMath::Clamp((Seconds - T) / 0.07f, 0.0f, 1.0f);
				Sample = Click + Air * Env * 0.62f;
			}
			else
			{
				Low += 0.08f * (Noise - Low);
				const float Env = FMath::Clamp(T / 0.025f, 0.0f, 1.0f) * FMath::Clamp((Seconds - T) / 0.09f, 0.0f, 1.0f);
				Sample = Low * Env * 0.48f;
			}
			Pcm[i] = static_cast<int16>(FMath::Clamp(Sample * 28000.0f, -32767.0f, 32767.0f));
		}
		Wave->ResetAudio();
		Wave->QueueAudio(Bytes.GetData(), Bytes.Num());
		Wave->Duration = Seconds + 0.05f;
	}
}

FMJBusMix UMJAudio::MixFor(EMJListen State, EMJBus Bus)
{
	// The one table of how each bus sounds from each place. Gain, low-pass (Hz), high-pass (Hz).
	// Helmet: music and radio like earphones (close, a little band-limited); the outside thin and dull,
	// because Mars carries sound badly and what you touch reaches you through the suit.
	auto M = [](float Gain, float LowPass = 20000.0f, float HighPass = 10.0f) { FMJBusMix Mix; Mix.Gain = Gain; Mix.LowPassHz = LowPass; Mix.HighPassHz = HighPass; return Mix; };
	switch (State)
	{
	case EMJListen::Helmet:
		switch (Bus)
		{
		case EMJBus::Music:    return M(1.0f, 14000.0f, 40.0f);
		case EMJBus::Radio:    return M(1.0f, 11000.0f, 80.0f);
		case EMJBus::Ambience: return M(1.0f, 2400.0f);
		case EMJBus::Sfx:      return M(1.0f, 2600.0f);
		default:               return M(1.0f);
		}
	case EMJListen::ThirdPerson:
		// Same world, but the music is only what leaks out of his helmet: faint and thin.
		switch (Bus)
		{
		case EMJBus::Music:    return M(0.3f, 2200.0f, 250.0f);
		case EMJBus::Radio:    return M(0.3f, 2200.0f, 300.0f);
		case EMJBus::Ambience: return M(1.0f, 2400.0f);
		case EMJBus::Sfx:      return M(1.0f, 2600.0f);
		case EMJBus::Breath:   return M(0.35f, 1800.0f);
		default:               return M(1.0f);
		}
	case EMJListen::Cab:
		// The cab speakers: fuller and a bit louder; the outside further away behind the walls.
		switch (Bus)
		{
		case EMJBus::Music:    return M(1.1f, 9000.0f, 30.0f);
		case EMJBus::Radio:    return M(1.15f, 9000.0f, 30.0f);
		case EMJBus::Ambience: return M(0.55f, 1200.0f);
		case EMJBus::Sfx:      return M(0.9f, 2000.0f);
		case EMJBus::Breath:   return M(0.85f);
		default:               return M(1.0f);
		}
	case EMJListen::CabVisorOpen:
		// Pressurised cab, visor up: almost an Earth mix. The breath is no longer in your ears.
		switch (Bus)
		{
		case EMJBus::Radio:    return M(1.1f, 12000.0f);
		case EMJBus::Ambience: return M(0.6f, 5000.0f);
		case EMJBus::Sfx:      return M(1.0f, 9000.0f);
		case EMJBus::Breath:   return M(0.15f);
		default:               return M(1.0f);
		}
	default:
		return M(1.0f);
	}
}

float UMJAudio::DuckFor(EMJBus Bus)
{
	// While someone speaks: the music and the radio step well back, the wind a little.
	switch (Bus)
	{
	case EMJBus::Music:
	case EMJBus::Radio:    return 0.35f;
	case EMJBus::Ambience: return 0.8f;
	default:               return 1.0f;
	}
}

EMJBus UMJAudio::BusOfCue(FName Cue)
{
	const FString Name = Cue.ToString();
	auto Starts = [&Name](const TCHAR* Prefix) { return Name.StartsWith(Prefix); };
	if (Starts(TEXT("A_UI_")) || Starts(TEXT("A_Comp_")) || Starts(TEXT("A_Warn")) || Starts(TEXT("A_Done")) || Starts(TEXT("A_Handoff"))) { return EMJBus::Ui; }
	if (Starts(TEXT("A_Radio_")) || Starts(TEXT("A_Orbit_")) || Starts(TEXT("A_Voice_"))) { return EMJBus::Voice; }
	if (Starts(TEXT("A_Music_"))) { return EMJBus::Music; }
	if (Starts(TEXT("A_Launch"))) { return EMJBus::Moment; }
	if (Starts(TEXT("A_Song_"))) { return EMJBus::Radio; }
	if (Starts(TEXT("A_Amb_")) || Starts(TEXT("A_Storm_"))) { return EMJBus::Ambience; }
	if (Starts(TEXT("A_Breath_")) || Starts(TEXT("A_Helmet_"))) { return EMJBus::Breath; }
	return EMJBus::Sfx;
}

UMJAudio* UMJAudio::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UMJAudio>() : nullptr;
}

void UMJAudio::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	for (int32 i = 0; i < (int32)EMJBus::Count; ++i)
	{
		Now[i] = MixFor(ListenState, (EMJBus)i);
	}
	if (UMJUserSettings* Settings = UMJUserSettings::Get())
	{
		SettingsHandle = Settings->OnChanged.AddUObject(this, &UMJAudio::RefreshVolumes);
	}
}

void UMJAudio::Deinitialize()
{
	if (UMJUserSettings* Settings = UMJUserSettings::Get())
	{
		Settings->OnChanged.Remove(SettingsHandle);
	}
	Super::Deinitialize();
}

bool UMJAudio::Has(FName Cue)
{
	return !Cue.IsNone() && Find(Cue, true) != nullptr;
}

float UMJAudio::PlayVoice(const FString& Lang, const FString& Key, bool bHelmetEcho)
{
	if (Key.IsEmpty())
	{
		return 0.0f;
	}
	const FName Cue(*FString::Printf(TEXT("A_Voice_%s_%s"), *Lang, *Key.Replace(TEXT("."), TEXT("_"))));
	USoundBase* Sound = Find(Cue, true);
	if (!Sound)
	{
		return 0.0f;
	}
	Play(Cue, 1.0f, 1.0f, EMJBus::Voice, bHelmetEcho);
	return Sound->GetDuration();
}

bool UMJAudio::IsSounding(FName Key) const
{
	for (const FMJLoop& Loop : Loops)
	{
		if (Loop.Cue == Key && Loop.Component && Loop.Component->IsPlaying()) { return true; }
	}
	return false;
}

USoundBase* UMJAudio::Find(FName Cue, bool bQuiet)
{
	if (TObjectPtr<USoundBase>* Known = Sounds.Find(Cue))
	{
		return *Known;
	}
	const FString Path = FString::Printf(TEXT("/Game/Audio/%s.%s"), *Cue.ToString(), *Cue.ToString());
	USoundBase* Sound = LoadObject<USoundBase>(nullptr, *Path, nullptr, LOAD_NoWarn);
	if (!Sound && !bQuiet)
	{
		UE_LOG(LogMJ, Warning, TEXT("Audio cue not found: %s"), *Cue.ToString());
	}
	Sounds.Add(Cue, Sound);
	return Sound;
}

float UMJAudio::BusVolume(EMJBus Bus) const
{
	const UMJUserSettings* Settings = UMJUserSettings::Get();
	if (!Settings)
	{
		return 1.0f;
	}
	float Own = Settings->SfxVolume; // Sfx, Ui, Breath
	switch (Bus)
	{
	case EMJBus::Music:    Own = Settings->MusicVolume; break;
	case EMJBus::Radio:    Own = Settings->MusicVolume * RadioGain; break;
	case EMJBus::Ambience: Own = Settings->AmbienceVolume; break;
	case EMJBus::Voice:    Own = Settings->VoiceVolume; break;
	default: break;
	}
	return Settings->MasterVolume * Own;
}

float UMJAudio::DuckNow(EMJBus Bus) const
{
	const bool bHushed = Bus != EMJBus::Moment && Bus != EMJBus::Voice && Bus != EMJBus::Ui;
	return FMath::Lerp(1.0f, DuckFor(Bus), Duck) * (bHushed ? 1.0f - 0.9f * Hush : 1.0f);
}

float UMJAudio::FinalVolume(EMJBus Bus, float Volume) const
{
	return Volume * BusVolume(Bus) * Now[(int32)Bus].Gain * DuckNow(Bus);
}

void UMJAudio::Apply(UAudioComponent* Component, EMJBus Bus, float Volume) const
{
	if (!Component)
	{
		return;
	}
	const FMJBusMix& Mix = Now[(int32)Bus];
	Component->SetVolumeMultiplier(FMath::Max(FinalVolume(Bus, Volume), 0.0001f));
	const bool bLow = Mix.LowPassHz < 19500.0f;
	Component->SetLowPassFilterEnabled(bLow);
	Component->SetLowPassFilterFrequency(bLow ? Mix.LowPassHz : 20000.0f);
	const bool bHigh = Mix.HighPassHz > 15.0f;
	Component->SetHighPassFilterEnabled(bHigh);
	Component->SetHighPassFilterFrequency(bHigh ? Mix.HighPassHz : 10.0f);
}

void UMJAudio::EnsureHelmetEcho()
{
	if (HelmetEcho)
	{
		return;
	}
	UWorld* World = GetWorld();
	FAudioDevice* Device = World ? World->GetAudioDeviceRaw() : nullptr;
	if (!Device)
	{
		return;
	}
	// A small closed volume: short early reflections, a tail under a third of a second, wet only.
	// The dry voice stays on the master. This is not the radio filter.
	USoundSubmix* Sub = NewObject<USoundSubmix>(this);
	USubmixEffectReverbPreset* Preset = NewObject<USubmixEffectReverbPreset>(Sub);
	FSubmixEffectReverbSettings Echo;
	Echo.ReflectionsDelay = 0.004f;
	Echo.GainHF = 0.7f;
	Echo.ReflectionsGain = 0.55f;
	Echo.LateDelay = 0.012f;
	Echo.DecayTime = 0.28f;
	Echo.Density = 0.7f;
	Echo.Diffusion = 0.55f;
	Echo.AirAbsorptionGainHF = 0.85f;
	Echo.DecayHFRatio = 0.6f;
	Echo.LateGain = 0.4f;
	Echo.Gain = 0.45f;
	Echo.WetLevel = 0.35f;
	Echo.DryLevel = 0.0f;
	Preset->SetSettings(Echo);
	Sub->SubmixEffectChain.Add(Preset);
	Sub->SetParentSubmix(&Device->GetMainSubmixObject(), false);
	if (GEngine)
	{
		if (FAudioDeviceManager* Manager = GEngine->GetAudioDeviceManager())
		{
			Manager->RegisterSoundSubmix(Sub); // SetParentSubmix alone does not put a runtime submix on the device
		}
	}
	HelmetEcho = Sub;
	UE_LOG(LogMJ, Log, TEXT("Audio: Elias helmet echo ready"));
}

void UMJAudio::PlayRegulator(bool bInhale)
{
	const float Volume = 0.42f;
	if (FinalVolume(EMJBus::Breath, Volume) <= 0.001f)
	{
		return;
	}
	TObjectPtr<USoundWaveProcedural>& Slot = bInhale ? BreathIn : BreathOut;
	if (!Slot)
	{
		Slot = NewObject<USoundWaveProcedural>(this);
		Slot->SetSampleRate(22050);
		Slot->NumChannels = 1;
		Slot->SampleByteSize = 2;
		Slot->bLooping = false;
	}
	QueueRegulator(Slot, bInhale);
	if (UAudioComponent* Component = UGameplayStatics::CreateSound2D(GetWorld(), Slot, 1.0f, 1.0f, 0.0f, nullptr, false, true))
	{
		Component->bIsUISound = true;
		Apply(Component, EMJBus::Breath, Volume);
		Component->Play();
		Shots.Add({ Component, EMJBus::Breath, Volume });
	}
}

void UMJAudio::Play(FName Cue, float Volume, float Pitch, EMJBus Bus, bool bHelmetEcho)
{
	if (Bus == EMJBus::Count) { Bus = BusOfCue(Cue); }
	if (USoundBase* Sound = Find(Cue))
	{
		if (FinalVolume(Bus, Volume) > 0.001f)
		{
			if (UAudioComponent* Component = UGameplayStatics::CreateSound2D(GetWorld(), Sound, 1.0f, Pitch, 0.0f, nullptr, false, true))
			{
				Component->bIsUISound = true; // heard under the pause menu too
				Apply(Component, Bus, Volume);
				if (bHelmetEcho)
				{
					EnsureHelmetEcho();
					if (HelmetEcho) { Component->SetSubmixSend(HelmetEcho, 0.55f); }
				}
				Component->Play();
				Shots.Add({ Component, Bus, Volume });
			}
		}
		const FString Name = Cue.ToString();
		if (!Name.StartsWith(TEXT("A_Step")) && !Name.StartsWith(TEXT("A_Breath_")) && Name != TEXT("A_UI_Hover")) { UE_LOG(LogMJ, Log, TEXT("Cue: %s"), *Name); }
		else { UE_LOG(LogMJ, Verbose, TEXT("Cue: %s"), *Name); }
	}
}

void UMJAudio::PlayAt(FName Cue, const FVector& Location, float Volume, float Pitch, EMJBus Bus, float RadiusCm)
{
	if (USoundBase* Sound = Find(Cue))
	{
		if (FinalVolume(Bus, Volume) > 0.001f)
		{
			// RadiusCm > 0: heard from where it happens (left, right, behind), fading with distance. One setting per radius.
			USoundAttenuation* Space = nullptr;
			if (RadiusCm > 0.0f)
			{
				TObjectPtr<USoundAttenuation>& Kept = Spaces.FindOrAdd(FMath::RoundToInt(RadiusCm));
				if (!Kept)
				{
					Kept = NewObject<USoundAttenuation>(this);
					Kept->Attenuation.bAttenuate = true;
					Kept->Attenuation.bSpatialize = true;
					Kept->Attenuation.AttenuationShapeExtents = FVector(FMath::Min(150.0f, RadiusCm * 0.25f));
					Kept->Attenuation.FalloffDistance = RadiusCm;
				}
				Space = Kept;
			}
			if (UAudioComponent* Component = UGameplayStatics::SpawnSoundAtLocation(GetWorld(), Sound, Location, FRotator::ZeroRotator, FMath::Max(FinalVolume(Bus, Volume), 0.0001f), Pitch, 0.0f, Space))
			{
				Apply(Component, Bus, Volume);
				Shots.Add({ Component, Bus, Volume });
			}
		}
		if (!Cue.ToString().StartsWith(TEXT("A_Stone_"))) { UE_LOG(LogMJ, Log, TEXT("Cue (world): %s"), *Cue.ToString()); }
		else { UE_LOG(LogMJ, Verbose, TEXT("Cue (world): %s"), *Cue.ToString()); }
	}
}

void UMJAudio::StartLoop(FName Cue, EMJBus Bus, float Volume, USceneComponent* AttachTo, FName Key, float RadiusCm)
{
	if (Key.IsNone()) { Key = Cue; }
	USoundBase* Sound = Find(Cue);
	if (!Sound)
	{
		return;
	}
	for (int32 i = Loops.Num() - 1; i >= 0; --i)
	{
		if (Loops[i].Cue != Key)
		{
			continue;
		}
		UAudioComponent* Live = Loops[i].Component;
		const bool bSame = Live && Live->GetSound() == Sound && Live->IsPlaying();
		if (bSame)
		{
			SetLoopVolume(Key, Volume);
			return;
		}
		// Dead, or a different track on this key: drop it so the new cue can start.
		if (Live) { Live->FadeOut(0.25f, 0.0f); }
		Loops.RemoveAt(i);
	}
	UAudioComponent* Component = nullptr;
	const float Final = FMath::Max(FinalVolume(Bus, Volume), 0.0001f);
	if (AttachTo)
	{
		Component = UGameplayStatics::SpawnSoundAttached(Sound, AttachTo, NAME_None, FVector::ZeroVector, EAttachLocation::KeepRelativeOffset, false, Final, 1.0f, 0.0f, nullptr, nullptr, false);
		if (Component)
		{
			// Heard across the site, fading with distance.
			Component->bOverrideAttenuation = true;
			Component->AttenuationOverrides.bAttenuate = true;
			Component->AttenuationOverrides.bSpatialize = true;
			Component->AttenuationOverrides.AttenuationShapeExtents = FVector(600.0f);
			Component->AttenuationOverrides.FalloffDistance = RadiusCm;
		}
	}
	else
	{
		Component = UGameplayStatics::CreateSound2D(GetWorld(), Sound, Final, 1.0f, 0.0f, nullptr, false, false);
		if (Component)
		{
			Component->bIsUISound = true; // keeps playing under the pause menu
		}
	}
	if (Component)
	{
		Apply(Component, Bus, Volume);
		Component->FadeIn(0.6f, Final);
		FMJLoop Loop;
		Loop.Component = Component;
		Loop.Cue = Key;
		Loop.Bus = Bus;
		Loop.Volume = Volume;
		Loops.Add(Loop);
		UE_LOG(LogMJ, Log, TEXT("Loop start: %s"), *Cue.ToString());
	}
}

void UMJAudio::StopLoop(FName Cue, float FadeSeconds)
{
	for (int32 i = Loops.Num() - 1; i >= 0; --i)
	{
		if (Loops[i].Cue == Cue)
		{
			if (Loops[i].Component)
			{
				Loops[i].Component->FadeOut(FadeSeconds, 0.0f);
			}
			Loops.RemoveAt(i);
			UE_LOG(LogMJ, Log, TEXT("Loop stop: %s"), *Cue.ToString());
		}
	}
}

void UMJAudio::StopAllLoops(FName Keep)
{
	// Keep: one loop that goes on (the lift-off music into the report).
	for (int32 i = Loops.Num() - 1; i >= 0; --i)
	{
		if (!Keep.IsNone() && Loops[i].Cue == Keep) { continue; }
		if (Loops[i].Component) { Loops[i].Component->FadeOut(0.3f, 0.0f); }
		Loops.RemoveAt(i);
	}
}

void UMJAudio::SetLoopPitch(FName Cue, float Pitch)
{
	for (FMJLoop& Loop : Loops)
	{
		if (Loop.Cue == Cue && Loop.Component) { Loop.Component->SetPitchMultiplier(Pitch); }
	}
}

void UMJAudio::SetLoopVolume(FName Cue, float Volume)
{
	for (FMJLoop& Loop : Loops)
	{
		if (Loop.Cue == Cue && Loop.Component)
		{
			Loop.Volume = Volume;
			Loop.Component->SetVolumeMultiplier(FMath::Max(FinalVolume(Loop.Bus, Volume), 0.0001f));
		}
	}
}

bool UMJAudio::IsLooping(FName Cue) const
{
	for (const FMJLoop& Loop : Loops)
	{
		if (Loop.Cue == Cue) { return true; }
	}
	return false;
}

void UMJAudio::RefreshVolumes()
{
	for (FMJLoop& Loop : Loops)
	{
		Apply(Loop.Component, Loop.Bus, Loop.Volume);
	}
	for (int32 i = Shots.Num() - 1; i >= 0; --i)
	{
		if (UAudioComponent* Component = Shots[i].Component.Get())
		{
			Apply(Component, Shots[i].Bus, Shots[i].Volume);
		}
		else
		{
			Shots.RemoveAtSwap(i);
		}
	}
}

float UMJAudio::LoopVolumeNow(FName Cue) const
{
	for (const FMJLoop& Loop : Loops)
	{
		if (Loop.Cue == Cue && Loop.Component) { return Loop.Component->VolumeMultiplier; }
	}
	return -1.0f;
}

void UMJAudio::SetListen(EMJListen Next, bool bInstant)
{
	if (Next == ListenState && !bInstant)
	{
		return;
	}
	UE_LOG(LogMJ, Log, TEXT("Listen: %s -> %s"), ListenName(ListenState), ListenName(Next));
	ListenState = Next;
	if (bInstant)
	{
		for (int32 i = 0; i < (int32)EMJBus::Count; ++i)
		{
			Now[i] = MixFor(ListenState, (EMJBus)i);
		}
		Hush = HushTarget;
		RefreshVolumes();
	}
}

void UMJAudio::SetSpeaking(bool bNow)
{
	if (bNow != bSpeaking)
	{
		UE_LOG(LogMJ, Verbose, TEXT("Speaking: %d"), bNow ? 1 : 0);
		bSpeaking = bNow;
	}
}

void UMJAudio::Tick(float DeltaTime)
{
	// Blend the mix toward the listening state, and the duck toward whether someone speaks.
	bool bMoved = false;
	for (int32 i = 0; i < (int32)EMJBus::Count; ++i)
	{
		const FMJBusMix Target = MixFor(ListenState, (EMJBus)i);
		FMJBusMix& Mix = Now[i];
		if (!FMath::IsNearlyEqual(Mix.Gain, Target.Gain, 0.001f) || !FMath::IsNearlyEqual(Mix.LowPassHz, Target.LowPassHz, 1.0f) || !FMath::IsNearlyEqual(Mix.HighPassHz, Target.HighPassHz, 0.5f))
		{
			Mix.Gain = FMath::FInterpTo(Mix.Gain, Target.Gain, DeltaTime, 3.0f);
			Mix.LowPassHz = BlendLog(Mix.LowPassHz, Target.LowPassHz, DeltaTime, 3.0f);
			Mix.HighPassHz = BlendLog(Mix.HighPassHz, Target.HighPassHz, DeltaTime, 3.0f);
			bMoved = true;
		}
	}
	const float DuckTarget = bSpeaking ? 1.0f : 0.0f;
	if (!FMath::IsNearlyEqual(Duck, DuckTarget, 0.001f))
	{
		// Quick to step back when someone speaks, slow to come back after.
		Duck = FMath::FInterpTo(Duck, DuckTarget, DeltaTime, bSpeaking ? 5.0f : 1.2f);
		if (FMath::IsNearlyEqual(Duck, DuckTarget, 0.001f)) { Duck = DuckTarget; }
		bMoved = true;
	}
	if (!FMath::IsNearlyEqual(Hush, HushTarget, 0.001f))
	{
		// Clears the room fast for the roar, gives it back slowly after.
		Hush = FMath::FInterpTo(Hush, HushTarget, DeltaTime, HushTarget > Hush ? 2.5f : 0.4f);
		if (FMath::IsNearlyEqual(Hush, HushTarget, 0.001f)) { Hush = HushTarget; }
		bMoved = true;
	}
	if (bMoved)
	{
		RefreshVolumes();
	}
	else
	{
		Shots.RemoveAllSwap([](const FMJShot& Shot) { return !Shot.Component.IsValid(); });
	}
}
