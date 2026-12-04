#include "MJUserSettings.h"
#include "MJCore.h"
#include "Engine/Engine.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "HAL/IConsoleManager.h"

UMJUserSettings* UMJUserSettings::Get()
{
	return GEngine ? Cast<UMJUserSettings>(GEngine->GetGameUserSettings()) : nullptr;
}

void UMJUserSettings::SetToDefaults()
{
	Super::SetToDefaults();
	for (int32 Tab = 0; Tab < (int32)EMJSettingsTab::Count; ++Tab)
	{
		if ((EMJSettingsTab)Tab != EMJSettingsTab::Video)
		{
			ResetTab((EMJSettingsTab)Tab);
		}
	}
	RenderScale = 0;
	AntiAliasing = 4;
	Gamma = 2.2f;
	FieldOfView = 90.0f;
	// First-launch defaults. The constructor always runs this; a saved GameUserSettings.ini then overwrites it.
	// High, hard 60. VSync stays off: on a 120 or 144 Hz panel it would not cap the GPU, and paired with a 60 limit it stutters.
	SetOverallScalabilityLevel(2);
	SetFrameRateLimit(60.0f);
	SetVSyncEnabled(false);
}

void UMJUserSettings::ResetTab(EMJSettingsTab Tab)
{
	switch (Tab)
	{
	case EMJSettingsTab::Language:
		Language = TEXT("en"); bSubtitles = true; SubtitleSize = 1; bSubtitleBackground = true;
		break;
	case EMJSettingsTab::Controls:
		MouseSensitivity = 1.0f; GamepadSensitivity = 1.0f; bInvertY = false; bVibration = true;
		break;
	case EMJSettingsTab::Keys:
		KeyOverrides.Reset();
		break;
	case EMJSettingsTab::Audio:
		MasterVolume = 0.8f; MusicVolume = 0.7f; SfxVolume = 0.8f; AmbienceVolume = 0.7f; VoiceVolume = 0.9f;
		break;
	case EMJSettingsTab::Video:
		// Display mode and resolution are left alone here: they go through the "keep this display?" flow.
		SetVSyncEnabled(false);
		SetFrameRateLimit(0.0f);
		SetOverallScalabilityLevel(2);
		RenderScale = 0; AntiAliasing = 4; Gamma = 2.2f; FieldOfView = 90.0f;
		break;
	case EMJSettingsTab::Game:
		Difficulty = 1; bMarkers = true; bCameraShake = true;
		break;
	case EMJSettingsTab::Accessibility:
		ColorVision = 0; TextSize = 1; bHoldToggle = false; bReduceMotion = false;
		break;
	default:
		break;
	}
}

void UMJUserSettings::ApplyNonResolutionSettings()
{
	Super::ApplyNonResolutionSettings();
	ApplyCustom();
}

void UMJUserSettings::ApplyCustom()
{
	MJ::SetLanguage(Language);

	if (GEngine)
	{
		GEngine->DisplayGamma = FMath::Clamp(Gamma, 1.6f, 2.8f);
	}
	if (IConsoleVariable* AA = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod")))
	{
		AA->Set(AntiAliasing, ECVF_SetByCode); // code priority: the project default would otherwise win
	}
	if (IConsoleVariable* Screen = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenPercentage")))
	{
		// 0 lets the engine choose (Auto).
		Screen->Set(RenderScale <= 0 ? 0.0f : (float)FMath::Clamp(RenderScale, 50, 100), ECVF_SetByCode);
	}
	if (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetRenderer())
	{
		const EColorVisionDeficiency Type =
			ColorVision == 1 ? EColorVisionDeficiency::Deuteranope :
			ColorVision == 2 ? EColorVisionDeficiency::Protanope :
			ColorVision == 3 ? EColorVisionDeficiency::Tritanope : EColorVisionDeficiency::NormalVision;
		FSlateApplication::Get().GetRenderer()->SetColorVisionDeficiencyType(Type, 10, ColorVision != 0, false);
	}
	OnChanged.Broadcast();
}

void UMJUserSettings::Commit()
{
	ApplyNonResolutionSettings();
	SaveSettings();
}
