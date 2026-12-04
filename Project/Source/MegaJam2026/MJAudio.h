// Audio: one place that plays every cue, applies the volume settings, and logs what was triggered.
// It also owns how the player hears the world (Docs/BANDE-SON.md, sections 1 and 2): the listening
// state (helmet, third person, cab, cab with the visor open) sets a mix for each bus, blended smoothly.
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "MJAudio.generated.h"

class UAudioComponent;
class USoundBase;
class USoundAttenuation;
class USoundSubmix;
class USoundWaveProcedural;

/** Every sound goes through one of these buses. Each bus has its own mix in each listening state. */
UENUM()
enum class EMJBus : uint8
{
	Music,     // moments of music (title, lift-off, end)
	Radio,     // the radio playlist
	Ambience,  // wind, storm, site background
	Sfx,       // the world: steps, machines, objects
	Ui,        // interface, Comp, suit alerts (inside the helmet, never muffled)
	Voice,     // people speaking, and the channel sounds around them
	Breath,    // the breath in the helmet, and what touches the helmet and suit itself (sand, whistle in the joints, fabric and joints)
	Moment,    // the few sounds that go through everything, helmet or not (the lift-off)
	Count UMETA(Hidden)
};

/** Where the player hears from. One owner writes it: UMJAudio::SetListen. */
UENUM()
enum class EMJListen : uint8
{
	Free,          // menus and end screens: no gear, a plain mix
	Helmet,        // first person, helmet closed
	ThirdPerson,   // an outside view: the music leaks from the helmet, faint
	Cab,           // in the truck: radio on the cab speakers
	CabVisorOpen,  // in a pressurised cab, visor up: almost an Earth mix (not in play yet; the mix is ready)
	Count UMETA(Hidden)
};

/** The mix of one bus in one listening state. */
struct FMJBusMix
{
	float Gain = 1.0f;
	float LowPassHz = 20000.0f;  // 20000 = open
	float HighPassHz = 10.0f;    // 10 = open
};

USTRUCT()
struct FMJLoop
{
	GENERATED_BODY()
	UPROPERTY() TObjectPtr<UAudioComponent> Component;
	FName Cue;
	EMJBus Bus = EMJBus::Sfx;
	float Volume = 1.0f;
};

/** A one-shot still playing: it follows the mix while it lasts. */
struct FMJShot
{
	TWeakObjectPtr<UAudioComponent> Component;
	EMJBus Bus = EMJBus::Sfx;
	float Volume = 1.0f;
};

UCLASS()
class UMJAudio : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static UMJAudio* Get(const UObject* WorldContext);

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickableWhenPaused() const override { return true; }
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UMJAudio, STATGROUP_Tickables); }

	/** One-shot, not spatialised (interface, suit, Comp, voices). Bus Count = the cue's own bus (BusOfCue).
	 *  bHelmetEcho: a short closed-helmet reverb on top of the dry voice (Elias only, 43a). */
	void Play(FName Cue, float Volume = 1.0f, float Pitch = 1.0f, EMJBus Bus = EMJBus::Count, bool bHelmetEcho = false);
	/** One breath of the regulator: a click and a hiss in, a short purge out. No lung in it (43a). */
	void PlayRegulator(bool bInhale);
	/** One-shot in the world. RadiusCm > 0: placed in space and fading out to that distance. */
	void PlayAt(FName Cue, const FVector& Location, float Volume = 1.0f, float Pitch = 1.0f, EMJBus Bus = EMJBus::Sfx, float RadiusCm = 0.0f);
	/** Starts a loop. Same cue already live on that key: only the volume is set. A different cue, or a dead entry, replaces it. */
	void StartLoop(FName Cue, EMJBus Bus, float Volume = 1.0f, USceneComponent* AttachTo = nullptr, FName Key = NAME_None, float RadiusCm = 9000.0f);
	void StopLoop(FName Cue, float FadeSeconds = 0.4f);
	void SetLoopPitch(FName Cue, float Pitch);
	void SetLoopVolume(FName Cue, float Volume);
	bool IsLooping(FName Cue) const;
	/** Whether a keyed sound started with StartLoop is still sounding (a one-time track ends by itself). */
	bool IsSounding(FName Key) const;
	/** Whether the cue exists, without a warning when it does not (music that is not in the game yet). */
	bool Has(FName Cue);
	/** Plays the recorded line for a text key in a language (A_Voice_<lang>_<key>), on the Voice bus.
	 *  Returns its length in seconds, or 0 when the line has no recording (the text is shown alone). */
	float PlayVoice(const FString& Lang, const FString& Key, bool bHelmetEcho = false);
	void StopAllLoops(FName Keep = NAME_None);

	/** The listening state. The mix blends to the new state over about a second (at once when bInstant). */
	void SetListen(EMJListen Next, bool bInstant = false);
	EMJListen Listen() const { return ListenState; }
	/** Someone is speaking: the music and the radio step back under the voice. */
	void SetSpeaking(bool bNow);
	bool IsSpeaking() const { return bSpeaking; }

	/** The bus a cue goes to when the caller does not say: by the start of its name. */
	static EMJBus BusOfCue(FName Cue);
	/** 0..1: everything but the moment, the voices and the interface steps back (the lift-off covers the world). */
	void SetHush(float Amount) { HushTarget = FMath::Clamp(Amount, 0.0f, 1.0f); }
	float HushNow() const { return Hush; }
	/** The target mix of a bus in a state (one table, in MJAudio.cpp). */
	static FMJBusMix MixFor(EMJListen State, EMJBus Bus);
	/** How far a bus is pulled down while someone speaks (1 = not at all). */
	static float DuckFor(EMJBus Bus);
	/** Section 40a(7): the radio's own volume, 0..1 (arrow keys in the truck); on top of the music slider. */
	float RadioGain = 0.8f;

	/** Volume a loop is playing at right now (test support); -1 if it is not running. */
	float LoopVolumeNow(FName Cue) const;
	/** The mix a bus has right now, blend included (test support). */
	FMJBusMix MixNow(EMJBus Bus) const { return Now[(int32)Bus]; }
	float DuckNow(EMJBus Bus) const;

private:
	USoundBase* Find(FName Cue, bool bQuiet = false);
	void EnsureHelmetEcho();
	float BusVolume(EMJBus Bus) const;
	float FinalVolume(EMJBus Bus, float Volume) const;
	void Apply(UAudioComponent* Component, EMJBus Bus, float Volume) const;
	void RefreshVolumes();

	UPROPERTY() TMap<FName, TObjectPtr<USoundBase>> Sounds;
	UPROPERTY() TObjectPtr<USoundSubmix> HelmetEcho;
	UPROPERTY() TObjectPtr<USoundWaveProcedural> BreathIn;
	UPROPERTY() TObjectPtr<USoundWaveProcedural> BreathOut;
	UPROPERTY() TMap<int32, TObjectPtr<USoundAttenuation>> Spaces; // PlayAt in space, one setting per radius (cm)
	UPROPERTY() TArray<FMJLoop> Loops;
	TArray<FMJShot> Shots;
	EMJListen ListenState = EMJListen::Free;
	FMJBusMix Now[(int32)EMJBus::Count];
	bool bSpeaking = false;
	float Duck = 0.0f;  // 0 = nobody speaking, 1 = fully under the voice
	float Hush = 0.0f, HushTarget = 0.0f;
	FDelegateHandle SettingsHandle;
};
