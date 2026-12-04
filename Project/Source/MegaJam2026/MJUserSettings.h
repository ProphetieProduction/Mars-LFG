// Every setting of the game. Stored in GameUserSettings; each one has an effect or is not shown.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameUserSettings.h"
#include "MJUserSettings.generated.h"

UENUM()
enum class EMJSettingsTab : uint8 { Language, Controls, Keys, Audio, Video, Game, Accessibility, Count };

DECLARE_MULTICAST_DELEGATE(FMJSettingsChanged);

UCLASS(config = GameUserSettings, configdonotcheckdefaults)
class UMJUserSettings : public UGameUserSettings
{
	GENERATED_BODY()

public:
	static UMJUserSettings* Get();

	// Language
	UPROPERTY(config) FString Language = TEXT("en");
	UPROPERTY(config) bool bSubtitles = true;
	UPROPERTY(config) int32 SubtitleSize = 1;          // 0 small, 1 medium, 2 large
	UPROPERTY(config) bool bSubtitleBackground = true;
	// Controls
	UPROPERTY(config) float MouseSensitivity = 1.0f;   // 0.2 .. 3
	UPROPERTY(config) float GamepadSensitivity = 1.0f; // 0.2 .. 3
	UPROPERTY(config) bool bInvertY = false;
	UPROPERTY(config) bool bVibration = true;
	// Keys: "Action|K|KeyName" or "Action|G|KeyName"
	UPROPERTY(config) TArray<FString> KeyOverrides;
	// Audio (0 .. 1)
	UPROPERTY(config) float MasterVolume = 0.8f;
	UPROPERTY(config) float MusicVolume = 0.7f;
	UPROPERTY(config) float SfxVolume = 0.8f;
	UPROPERTY(config) float AmbienceVolume = 0.7f;
	UPROPERTY(config) float VoiceVolume = 0.9f;        // people speaking, and their channel sounds
	// Video (window mode, resolution, vsync, frame limit and quality live in the base class)
	UPROPERTY(config) int32 RenderScale = 0;           // 0 = Auto, else percent 50..100
	UPROPERTY(config) int32 AntiAliasing = 4;          // 1 FXAA, 2 TAA, 4 TSR
	UPROPERTY(config) float Gamma = 2.2f;              // 1.6 .. 2.8
	UPROPERTY(config) float FieldOfView = 90.0f;       // 70 .. 110
	// Game
	UPROPERTY(config) int32 Difficulty = 1;            // 0 Exploration, 1 Survival, 2 Extreme
	UPROPERTY(config) bool bMarkers = true;
	UPROPERTY(config) bool bCameraShake = true;
	// Accessibility
	UPROPERTY(config) int32 ColorVision = 0;           // 0 off, 1 deuteranope, 2 protanope, 3 tritanope
	UPROPERTY(config) int32 TextSize = 1;              // 0 small, 1 medium, 2 large
	UPROPERTY(config) bool bHoldToggle = false;        // long actions: press once instead of holding
	UPROPERTY(config) bool bReduceMotion = false;

	FMJSettingsChanged OnChanged;

	virtual void SetToDefaults() override;
	virtual void ApplyNonResolutionSettings() override;

	/** Applies our own values (language, gamma, AA, colour vision, render scale) and notifies listeners. */
	void ApplyCustom();
	/** Apply everything that is immediate, save, notify. */
	void Commit();
	void ResetTab(EMJSettingsTab Tab);

	float TextScale() const { return TextSize == 0 ? 0.88f : (TextSize == 2 ? 1.22f : 1.0f); }
	float SuitDrainScale() const { return Difficulty == 0 ? 0.6f : (Difficulty == 2 ? 1.5f : 1.0f); }
	bool MotionAllowed() const { return !bReduceMotion; }
};
