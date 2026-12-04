// Shared foundations: log, data paths, localisation table, input action table.
#pragma once

#include "CoreMinimal.h"
#include "InputCoreTypes.h"

DECLARE_LOG_CATEGORY_EXTERN(LogMJ, Log, All);

class FJsonObject;

namespace MJ
{
	/** Content/Data on disk (staged as UFS in packaged builds). */
	FString DataDir();
	/** The game version, ProjectVersion of DefaultGame.ini (read from the config, so a package has it too). */
	FString Version();
	TSharedPtr<FJsonObject> ReadJsonFile(const FString& Path);
	FString FontDir();

	// ---- Localisation: every on-screen string goes through T(). ----
	void LoadTexts();
	void SetLanguage(const FString& Code);
	const FString& Language();
	const TArray<FString>& Languages();
	FString S(const FString& Key);
	FText T(const FString& Key);
	/** True if the key exists in English (every key does in French too: the Texts test). */
	bool Has(const FString& Key);
	/** Replaces {0}, {1}... */
	FText TF(const FString& Key, const TArray<FString>& Args);
	/** All keys of one language (used by tests). */
	TArray<FString> TextKeys(const FString& Code);

	// ---- Input: actions and default keys come from Content/Data/Input.json. ----
	struct FAction
	{
		FString Id;
		TArray<FKey> Keyboard;
		TArray<FKey> Gamepad;
	};

	void LoadInput();
	const TArray<FAction>& Actions();
	/** Effective keys (defaults + player remaps). */
	TArray<FKey> Keys(const FString& ActionId, bool bGamepad);
	FKey Axis(const FString& AxisId);
	/** Remap; if the key already drives another action in a shared context, the two swap. */
	void Rebind(const FString& ActionId, bool bGamepad, FKey NewKey);
	void ResetBindings();
	/** Short label of the key the player would press now (follows the last device used). */
	FString KeyLabel(const FString& ActionId);
	FString KeyName(FKey Key);
	void NoteDevice(bool bGamepad);
	bool UsingGamepad();

	/** The number in a robot's name: GarfBot 01, 02, 03. */
	inline FString RobotNumber(int32 Index) { return FString::Printf(TEXT("%02d"), Index + 1); }
}
