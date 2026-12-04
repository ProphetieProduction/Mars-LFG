#include "MJCore.h"
#include "MJUserSettings.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogMJ);
IMPLEMENT_PRIMARY_GAME_MODULE(FDefaultGameModuleImpl, MegaJam2026, "MegaJam2026");

namespace
{
	TMap<FString, TMap<FString, FString>> GTexts;
	TArray<FString> GLanguages;
	FString GLanguage = TEXT("en");

	TArray<MJ::FAction> GActions;
	TMap<FString, FKey> GAxes;
	TMap<FString, TArray<FString>> GContexts;
	bool GGamepad = false;

	TSharedPtr<FJsonObject> ReadJson(const FString& Path) { return MJ::ReadJsonFile(Path); }
}

TSharedPtr<FJsonObject> MJ::ReadJsonFile(const FString& Path)
	{
		FString Raw;
		TSharedPtr<FJsonObject> Obj;
		if (!FFileHelper::LoadFileToString(Raw, *Path))
		{
			UE_LOG(LogMJ, Error, TEXT("Missing data file: %s"), *Path);
			return Obj;
		}
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Raw);
		if (!FJsonSerializer::Deserialize(Reader, Obj) || !Obj.IsValid())
		{
			UE_LOG(LogMJ, Error, TEXT("Invalid JSON: %s"), *Path);
		}
		return Obj;
	}

namespace
{
	bool ShareContext(const FString& A, const FString& B)
	{
		for (const auto& Pair : GContexts)
		{
			if (Pair.Value.Contains(A) && Pair.Value.Contains(B))
			{
				return true;
			}
		}
		return false;
	}

	FString OverridePrefix(const FString& ActionId, bool bGamepad)
	{
		return ActionId + (bGamepad ? TEXT("|G|") : TEXT("|K|"));
	}

	void StoreOverride(const FString& ActionId, bool bGamepad, FKey Key)
	{
		UMJUserSettings* Settings = UMJUserSettings::Get();
		if (!Settings)
		{
			return;
		}
		const FString Prefix = OverridePrefix(ActionId, bGamepad);
		Settings->KeyOverrides.RemoveAll([&](const FString& Line) { return Line.StartsWith(Prefix); });
		Settings->KeyOverrides.Add(Prefix + Key.GetFName().ToString());
	}
}

FString MJ::DataDir() { return FPaths::ProjectContentDir() / TEXT("Data"); }

FString MJ::Version()
{
	FString V;
	if (GConfig)
	{
		GConfig->GetString(TEXT("/Script/EngineSettings.GeneralProjectSettings"), TEXT("ProjectVersion"), V, GGameIni);
	}
	return V.IsEmpty() ? TEXT("?") : V;
}

FString MJ::FontDir() { return FPaths::ProjectContentDir() / TEXT("Fonts"); }

void MJ::LoadTexts()
{
	GTexts.Reset();
	GLanguages.Reset();
	for (const TCHAR* Code : { TEXT("en"), TEXT("fr") })
	{
		const TSharedPtr<FJsonObject> Obj = ReadJson(DataDir() / TEXT("Lang") / (FString(Code) + TEXT(".json")));
		if (!Obj.IsValid())
		{
			continue;
		}
		TMap<FString, FString>& Table = GTexts.Add(Code);
		for (const auto& Pair : Obj->Values)
		{
			FString Value;
			if (Pair.Value.IsValid() && Pair.Value->TryGetString(Value))
			{
				Table.Add(FString(Pair.Key), Value);
			}
		}
		GLanguages.Add(Code);
	}
	UE_LOG(LogMJ, Log, TEXT("Texts loaded: %d language(s)"), GLanguages.Num());
}

void MJ::SetLanguage(const FString& Code)
{
	if (GTexts.Contains(Code) && GLanguage != Code)
	{
		UE_LOG(LogMJ, Log, TEXT("Language: %s -> %s"), *GLanguage, *Code);
		GLanguage = Code;
	}
}

const FString& MJ::Language() { return GLanguage; }
const TArray<FString>& MJ::Languages() { return GLanguages; }

FString MJ::S(const FString& Key)
{
	if (const TMap<FString, FString>* Table = GTexts.Find(GLanguage))
	{
		if (const FString* Found = Table->Find(Key))
		{
			return *Found;
		}
	}
	if (const TMap<FString, FString>* Table = GTexts.Find(TEXT("en")))
	{
		if (const FString* Found = Table->Find(Key))
		{
			return *Found;
		}
	}
	UE_LOG(LogMJ, Warning, TEXT("Missing text key: %s"), *Key);
	return Key;
}

FText MJ::T(const FString& Key) { return FText::FromString(S(Key)); }

bool MJ::Has(const FString& Key)
{
	const TMap<FString, FString>* Table = GTexts.Find(TEXT("en"));
	return Table && Table->Contains(Key);
}

FText MJ::TF(const FString& Key, const TArray<FString>& Args)
{
	FString Out = S(Key);
	for (int32 i = 0; i < Args.Num(); ++i)
	{
		Out.ReplaceInline(*FString::Printf(TEXT("{%d}"), i), *Args[i]);
	}
	return FText::FromString(Out);
}

TArray<FString> MJ::TextKeys(const FString& Code)
{
	TArray<FString> Keys;
	if (const TMap<FString, FString>* Table = GTexts.Find(Code))
	{
		Table->GetKeys(Keys);
	}
	return Keys;
}

void MJ::LoadInput()
{
	GActions.Reset();
	GAxes.Reset();
	GContexts.Reset();
	const TSharedPtr<FJsonObject> Obj = ReadJson(DataDir() / TEXT("Input.json"));
	if (!Obj.IsValid())
	{
		return;
	}
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (Obj->TryGetArrayField(TEXT("actions"), List))
	{
		for (const TSharedPtr<FJsonValue>& Entry : *List)
		{
			const TSharedPtr<FJsonObject>* ActionObj = nullptr;
			if (!Entry.IsValid() || !Entry->TryGetObject(ActionObj) || !ActionObj || !ActionObj->IsValid())
			{
				continue;
			}
			FAction Action;
			Action.Id = (*ActionObj)->GetStringField(TEXT("id"));
			const TArray<TSharedPtr<FJsonValue>>* KeyList = nullptr;
			if ((*ActionObj)->TryGetArrayField(TEXT("keyboard"), KeyList))
			{
				for (const auto& K : *KeyList) { if (K.IsValid()) { Action.Keyboard.Add(FKey(*K->AsString())); } }
			}
			if ((*ActionObj)->TryGetArrayField(TEXT("gamepad"), KeyList))
			{
				for (const auto& K : *KeyList) { if (K.IsValid()) { Action.Gamepad.Add(FKey(*K->AsString())); } }
			}
			GActions.Add(MoveTemp(Action));
		}
	}
	const TSharedPtr<FJsonObject>* Axes = nullptr;
	if (Obj->TryGetObjectField(TEXT("axes"), Axes))
	{
		for (const auto& Pair : (*Axes)->Values)
		{
			if (Pair.Value.IsValid())
			{
				GAxes.Add(FString(Pair.Key), FKey(*Pair.Value->AsString()));
			}
		}
	}
	const TSharedPtr<FJsonObject>* Contexts = nullptr;
	if (Obj->TryGetObjectField(TEXT("contexts"), Contexts))
	{
		for (const auto& Pair : (*Contexts)->Values)
		{
			if (!Pair.Value.IsValid())
			{
				continue;
			}
			TArray<FString>& Ids = GContexts.Add(FString(Pair.Key));
			for (const auto& V : Pair.Value->AsArray())
			{
				if (V.IsValid()) { Ids.Add(V->AsString()); }
			}
		}
	}
	UE_LOG(LogMJ, Log, TEXT("Input loaded: %d action(s)"), GActions.Num());
}

const TArray<MJ::FAction>& MJ::Actions() { return GActions; }

TArray<FKey> MJ::Keys(const FString& ActionId, bool bGamepad)
{
	if (const UMJUserSettings* Settings = UMJUserSettings::Get())
	{
		const FString Prefix = OverridePrefix(ActionId, bGamepad);
		for (const FString& Line : Settings->KeyOverrides)
		{
			if (Line.StartsWith(Prefix))
			{
				return { FKey(*Line.RightChop(Prefix.Len())) };
			}
		}
	}
	for (const FAction& Action : GActions)
	{
		if (Action.Id == ActionId)
		{
			return bGamepad ? Action.Gamepad : Action.Keyboard;
		}
	}
	return {};
}

FKey MJ::Axis(const FString& AxisId)
{
	const FKey* Found = GAxes.Find(AxisId);
	return Found ? *Found : EKeys::Invalid;
}

void MJ::Rebind(const FString& ActionId, bool bGamepad, FKey NewKey)
{
	const TArray<FKey> Previous = Keys(ActionId, bGamepad);
	for (const FAction& Other : GActions)
	{
		if (Other.Id != ActionId && ShareContext(Other.Id, ActionId) && Keys(Other.Id, bGamepad).Contains(NewKey))
		{
			// Swap: the other action takes the key this one is giving up.
			StoreOverride(Other.Id, bGamepad, Previous.Num() ? Previous[0] : EKeys::Invalid);
			UE_LOG(LogMJ, Log, TEXT("Binding swap: %s <-> %s"), *ActionId, *Other.Id);
		}
	}
	StoreOverride(ActionId, bGamepad, NewKey);
	UE_LOG(LogMJ, Log, TEXT("Binding: %s (%s) = %s"), *ActionId, bGamepad ? TEXT("gamepad") : TEXT("keyboard"), *NewKey.GetFName().ToString());
	if (UMJUserSettings* Settings = UMJUserSettings::Get())
	{
		Settings->SaveSettings();
	}
}

void MJ::ResetBindings()
{
	if (UMJUserSettings* Settings = UMJUserSettings::Get())
	{
		Settings->KeyOverrides.Reset();
		Settings->SaveSettings();
	}
}

FString MJ::KeyName(FKey Key)
{
	if (!Key.IsValid())
	{
		return TEXT("—");
	}
	return Key.GetDisplayName(false).ToString();
}

FString MJ::KeyLabel(const FString& ActionId)
{
	TArray<FKey> Found = Keys(ActionId, GGamepad);
	if (Found.Num() == 0 || !Found[0].IsValid())
	{
		Found = Keys(ActionId, !GGamepad);
	}
	return Found.Num() ? KeyName(Found[0]) : TEXT("—");
}

void MJ::NoteDevice(bool bGamepad) { GGamepad = bGamepad; }
bool MJ::UsingGamepad() { return GGamepad; }
