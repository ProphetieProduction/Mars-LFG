// Interface, all in Slate: the screen stack (menus), the in-game HUD with Comp, and the fade.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "Fonts/SlateFontInfo.h"
#include "Widgets/SLeafWidget.h"
#include "MJUserSettings.h"
#include "MJMovie.h"
#include "MJCore.h"
#include "MJUi.generated.h"

class AMJGameMode;
class AMJPlayerController;
class AMJHUD;

struct FMJItem
{
	FText Label;
	FText Help;
	TFunction<FText()> Value;   // first value column (optional)
	TFunction<FText()> Value2;  // second value column (optional, key rows)
	TFunction<void()> OnActivate;
	TFunction<void(int32)> OnAdjust;          // -1 / +1
	TFunction<void(int32)> OnActivateColumn;  // key rows: 0 keyboard, 1 gamepad
	bool bEnabled = true;
	bool bLocked = false;  // greyed with a padlock, a company card on hover, nothing behind it (the Co-op button, brief 3.35 P1.6)
	// Card screens only: the picture (Content/Data/Ui, no extension), a short line under the title, a line under the help, a 1..3 rating.
	FString Image;
	FText Tag;
	FText Note;
	int32 Rating = 0;
};

struct FMJScreen
{
	FName Id;
	FText Title;
	FText Subtitle;
	TArray<FMJItem> Items;
	TArray<FText> Tabs;
	int32 Tab = 0;
	TFunction<void(int32)> OnTab;
	/** Paragraphs. A line starting with "# " is a heading; one starting with "~ " is shown in grey. */
	TArray<FString> Body;
	bool bAutoScroll = false;
	/** Darkens the whole view (pause, report) instead of the left side only. */
	bool bFullShade = false;
	/** The items are big picture cards side by side (the choice of mode at New game), not rows. */
	bool bCards = false;
	TFunction<void()> OnBack;
	float Countdown = 0.0f;
	TFunction<void()> OnCountdown;
};

/** One level of the screen stack. The top entry is the current screen. */
struct FMJEntry
{
	TFunction<FMJScreen()> Build;
	FMJScreen Screen;
	int32 Selected = 0;
	int32 Column = 0;
	float Age = 0.0f;
	float Scroll = 0.0f;
	float CountdownLeft = 0.0f;
};

/** Key capture for remapping. */
UENUM()
enum class EMJCapture : uint8 { Idle, Listening };

namespace MJStyle
{
	FSlateFontInfo Font(int32 Weight, float Size); // 0 regular, 1 medium, 2 semibold, 3 the helmet readout (Share Tech Mono)
	/** A picture of Content/Data/Ui (PNG, without extension); null if the file is not there. */
	const FSlateBrush* Image(const FString& Name);
	/** Decode Odette's talk and idle frames once, at the menu, so the first portrait in play does not hitch. */
	void PreloadOdette();
	const FSlateBrush* Rounded(float Radius);
	inline const FLinearColor GoldSite(1.0f, 0.62f, 0.12f);
	inline const FLinearColor BlueSite(0.55f, 0.82f, 1.0f);
	inline const FLinearColor Panel(0.045f, 0.042f, 0.04f);
	inline const FLinearColor Accent(0.93f, 0.42f, 0.16f);
	inline const FLinearColor Ink(0.94f, 0.92f, 0.88f);
	inline const FLinearColor Dim(0.62f, 0.60f, 0.57f);
	inline const FLinearColor Night(0.035f, 0.03f, 0.03f);
	inline const FLinearColor Good(0.55f, 0.9f, 0.62f);
	inline const FLinearColor Bad(0.95f, 0.3f, 0.22f);
	/** The truck block's orange: a battery at 40 percent and under, above the red line. */
	inline const FLinearColor Warn(0.98f, 0.7f, 0.2f);

	/** Whole units. The truck block, the hose gauge and the Comp meters share this rounding. */
	inline int32 Whole(float Value)
	{
		return FMath::RoundToInt(Value);
	}

	/** 0..100, the hose gauge's percent: round the ratio, then clamp. */
	inline int32 TankPercent(float Have, float Room)
	{
		return Room > 0.0f ? FMath::Clamp(Whole(Have / Room * 100.0f), 0, 100) : 0;
	}

	/** "N / M" (hud.fuel.amount). Truck tank, ship tank, refineries, gear count. */
	inline FString TankText(float Have, float Room)
	{
		return MJ::TF(TEXT("hud.fuel.amount"), { FString::FromInt(Whole(Have)), FString::FromInt(Whole(Room)) }).ToString();
	}

	/** "N %", the figure on the truck block's battery row. */
	inline FString PercentText(float Percent)
	{
		return FString::Printf(TEXT("%d %%"), Whole(Percent));
	}

	/** Red at a shown 20 and under, orange at a shown 40 and under, green above. Truck, suit, robots. */
	inline FLinearColor BatteryColour(float Percent)
	{
		const int32 Shown = Whole(Percent);
		return Shown <= 20 ? Bad : (Shown <= 40 ? Warn : Good);
	}

	/**
	 * Arguments of objective.detail.fuel, in order: ship N, ship max, ship percent, truck tank N, truck tank max,
	 * refinery 1 N, refinery 2 N, refinery max. Same rounding as the hose gauge.
	 */
	inline TArray<FString> FuelLineArgs(float ShipFuel, float ShipMax, float TrailerFuel, float TrailerMax, float RefineryA, float RefineryB, float RefineryMax)
	{
		return {
			FString::FromInt(Whole(ShipFuel)),
			FString::FromInt(Whole(ShipMax)),
			FString::FromInt(TankPercent(ShipFuel, ShipMax)),
			FString::FromInt(Whole(TrailerFuel)),
			FString::FromInt(Whole(TrailerMax)),
			FString::FromInt(Whole(RefineryA)),
			FString::FromInt(Whole(RefineryB)),
			FString::FromInt(Whole(RefineryMax))
		};
	}
}

/** The single viewport widget. Paints HUD, then the current screen, then the fade; takes menu input. */
class SMJRoot : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SMJRoot) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, AMJHUD* InOwner);

	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(1920.0, 1080.0); }
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FNavigationReply OnNavigation(const FGeometry& MyGeometry, const FNavigationEvent& InNavigationEvent) override { return FNavigationReply::Stop(); }

private:
	TWeakObjectPtr<AMJHUD> Owner;
};

UCLASS()
class AMJHUD : public AHUD
{
	GENERATED_BODY()

public:
	AMJHUD();
	virtual void Tick(float DeltaSeconds) override;
	/** The film of dust the storm leaves on the visor (Docs/CIEL-METEO.md, section 4). */
	void TickGrit(float DeltaSeconds);
	float GritAmount() const { return GritFilm; }
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	// ---- Screens ----
	void OpenMain();
	void OpenPause();
	void OpenReport();
	void OpenConfirmLeave();
	void OpenCredits();
	/** The choice of mode before a new game; the mode from the settings is the one already lit. */
	void OpenNewGame();
	/** A film screen (MJMovie.cpp) on top of the stack; it pops itself, then OnDone(true if watched to the end). */
	void OpenMovie(const TArray<FString>& Names, MJMovie::EUse Use, bool bSkippable, TFunction<void(bool)> OnDone);
	void CloseAll();
	bool HasScreens() const { return Stack.Num() > 0; }
	FMJEntry* Top() { return Stack.Num() ? &Stack.Last() : nullptr; }
	const FMJEntry* Top() const { return Stack.Num() ? &Stack.Last() : nullptr; }
	FName TopId() const { return Stack.Num() ? Stack.Last().Screen.Id : NAME_None; }
	void OpenSettings(EMJSettingsTab Tab);
	/** Scene captures only: opens or closes the character sheets (T on foot). */
	void ShowSheetsForCapture(bool bOn) { bSheets = bOn; SheetMenu = -1; }

	// ---- Menu input (from SMJRoot) ----
	void Navigate(int32 Direction);
	void Adjust(int32 Direction);
	void Activate();
	void Back();
	void TabBy(int32 Direction);
	void SelectTab(int32 Index);
	void Hover(int32 Index, int32 Column);
	void Scroll(float Amount);
	EMJCapture Capture() const { return CaptureState; }
	void KeyCaptured(FKey Key);

	// ---- Fade, HUD, toast ----
	void FadeTo(float Target, float Seconds);
	void SetFade(float Alpha) { Fade = FadeTarget = Alpha; }
	float FadeAlpha() const { return Fade; }
	void SetHudVisible(bool bVisible) { bHudVisible = bVisible; }
	/** The Comp window is open: the mouse pointer is shown and its clicks reach the window. */
	void SetPointer(bool bShown);
	bool PointerShown() const { return bPointer; }
	/** A click in the HUD, in 1080p units; true if something took it. */
	bool HudClick(FVector2D Point);
	/** The Comp is open on the Suit page: the 3D doll is built and captured, only then (MJSuitDoll.cpp). */
	bool SuitPageOpen() const;
	/** Suit-page rebind is armed, or the key it took is still down. Player input must not also act on that press. */
	bool SuitRebindBlocks(const AMJPlayerController* PC) const;
	/** The doll on the Suit page: a press on it starts a turn by dragging; moves turn it; release ends it. */
	bool DollPress(FVector2D Point);
	bool DollDragging() const { return bDollDrag; }
	void DollMove(float DeltaX);
	void DollRelease() { bDollDrag = false; }
	/** The robot sheet's recharge range bar (brief 3.35 AGENCY): a press near a handle starts a drag; moves set it; release replans. */
	bool SliderPress(FVector2D Point);
	bool SliderDragging() const { return BarDrag != 0; }
	void SliderMove(FVector2D Point);
	void SliderRelease();
	bool HudVisible() const { return bHudVisible; }
	/** A line spoken during a cinematic (no HUD then): shown at the bottom, film style. Empty text clears it. */
	void SetCineLine(FName Who, const FText& Text) { CineWho = Who; CineText = Text; }
	/** Development only (-MJHandoff): a test run has ended and the controls are the player's; fireworks for a few seconds. */
	void StartHandoff() { HandoffStart = FPlatformTime::Seconds(); }
	void Toast(const FText& Text);
	bool CurrentToast(FText& Out) const;

	AMJGameMode* Game() const;
	AMJPlayerController* Player() const;

	/** HUD painting (MJHudPaint.cpp). */
	void PaintHud(struct FMJPainter& P) const;
	void PaintCineLine(struct FMJPainter& P) const;
	void PaintHandoff(struct FMJPainter& P) const;
	/** The Comp window (MJCompPaint.cpp). */
	void PaintComp(struct FMJPainter& P) const;
	/** Four quarter-screen character sheets (T on foot). Elias is the only one that takes orders. */
	void PaintSheets(struct FMJPainter& P) const;

private:
	void Ensure();
	void Push(TFunction<FMJScreen()> Build);
	void Pop();
	void Rebuild();
	void SyncInput();
	void Sound(const TCHAR* Cue) const;
	void SetCapture(EMJCapture Next);
	/** The Suit page: while a row's key is being changed, the next key pressed becomes that action's key. */
	void PollSuitKey();
	/** T on foot opens the four character sheets. Closes them when the Comp, the map, or a screen takes the pointer. */
	void PollSheets();

	// Builders (MJScreens.cpp)
	FMJScreen BuildMain();
	FMJScreen BuildPause();
	FMJScreen BuildLoad();
	FMJScreen BuildNewGame();
	FMJScreen BuildSave();
	FMJScreen BuildSettings();
	FMJScreen BuildCredits();
	FMJScreen BuildReport();
	FMJScreen BuildConfirm(FText Question, FText Detail, FText YesLabel, TFunction<void()> OnYes);
	FMJScreen BuildKeepDisplay();
	void OpenConfirm(FText Question, FText Detail, FText YesLabel, TFunction<void()> OnYes);
	void ChangeDisplay(TFunction<void(UMJUserSettings*)> Change);
	void AddSettingsItems(FMJScreen& Screen, EMJSettingsTab Tab);

	TSharedPtr<SMJRoot> Root;
	TArray<FMJEntry> Stack;
	EMJSettingsTab SettingsTab = EMJSettingsTab::Language;
	EMJCapture CaptureState = EMJCapture::Idle;
	FString CaptureAction;
	bool bCaptureGamepad = false;

	float Fade = 1.0f;
	float FadeTarget = 1.0f;
	float FadeSpeed = 1.0f;
	bool bHudVisible = false;
	FName CineWho;
	FText CineText;
	double HandoffStart = 0.0;
	bool bPointer = false;
	// What can be clicked in the Comp window, rebuilt at each paint: what (0 device, 1 row, 2 up, 3 down, 4 tick box), index, rectangle.
	struct FHit { int32 What; int32 Index; FVector2D Min; FVector2D Max; };
	bool SheetClick(const FHit& Hit);
	mutable TArray<FHit> Hits;
	// The robot sheet: which priority box has its drop-down open (-1 none), and the recharge range bar drawn last (1080p units).
	mutable int32 MenuRow = -1;
	// Character sheets (T on foot). SheetRow is Elias's selected line. SheetMenu is that line's open drop-down, or -1.
	bool bSheets = false;
	int32 SheetRow = 3;
	int32 SheetMenu = -1;
	mutable FVector2D BarMin = FVector2D::ZeroVector;
	mutable FVector2D BarMax = FVector2D::ZeroVector;
	mutable int32 BarRobot = -1;
	int32 BarDrag = 0; // 0 none, 1 the low handle, 2 the high handle
	int32 SuitKeyRow = -1;      // the Suit page's equipment row whose key is being changed (-1 none)
	FKey SuitSwallowKey;        // the key that capture took; kept until it is released
	bool bDollDrag = false;
	mutable FVector2D DollMin = FVector2D::ZeroVector; // where the doll was drawn (1080p units), for the drag
	mutable FVector2D DollMax = FVector2D::ZeroVector;
	bool bInputPending = false;
	bool bInputReady = false; // the input system is not up during the very first frames
	FText ToastText;
	double ToastUntil = 0.0;
	float GritFilm = 0.0f;      // 0 clean .. 1 the edges caked with dust
};

/** Drawing helper shared by the menu and HUD painters. Coordinates are in 1080p units. */
struct FMJPainter
{
	FSlateWindowElementList& Out;
	const FGeometry& Geo;
	int32 Layer;
	float U;          // local units per 1080p unit
	float TextScale;  // accessibility text size
	FVector2D Size;   // in 1080p units

	void Box(FVector2D Pos, FVector2D BoxSize, const FLinearColor& Colour) const;
	void RBox(FVector2D Pos, FVector2D BoxSize, float Radius, const FLinearColor& Colour) const;
	void Image(FVector2D Pos, FVector2D ImageSize, const FSlateBrush* Brush, const FLinearColor& Tint = FLinearColor::White) const;
	/** Part of a circle; angles in degrees, clockwise from the top. */
	void Arc(FVector2D Centre, float Radius, float From, float To, const FLinearColor& Colour, float Thickness) const;
	/** The Garf mark: a white G on an orange tile. Drawn 0..1 writes the letter; Pulse 0..1 stirs its core. */
	void Garf(FVector2D Centre, float TileSize, float Drawn, float Pulse) const;
	void Text(FVector2D Pos, const FString& String, int32 Weight, float FontSize, const FLinearColor& Colour) const;
	FVector2D Measure(const FString& String, int32 Weight, float FontSize) const;
	void TextCentred(FVector2D Centre, const FString& String, int32 Weight, float FontSize, const FLinearColor& Colour) const;
	/** Word-wrapped; returns the height used. */
	float Wrapped(FVector2D Pos, float Width, const FString& String, int32 Weight, float FontSize, const FLinearColor& Colour, bool bCentre = false) const;
	TArray<FString> Wrap(const FString& String, float Width, int32 Weight, float FontSize) const;
	void Lines(const TArray<FVector2D>& Points, const FLinearColor& Colour, float Thickness) const;
	void Ring(FVector2D Centre, float Radius, const FLinearColor& Colour, float Thickness) const;
	void ShadeLeft(float Width, float Alpha) const;
};

/** Where the rows and tabs of a screen sit; used by both paint and mouse. */
struct FMJLayout
{
	float X = 130.0f;
	float RowHeight = 44.0f;
	float ItemsTop = 330.0f;
	float TabsTop = 250.0f;
	float BodyTop = 270.0f;
	float BodyBottom = 800.0f;
	float ValueX = 470.0f;
	float Value2X = 760.0f;
	TArray<FVector2D> TabSpans; // x start / end per tab
	static FMJLayout For(const FMJScreen& Screen, const FMJPainter& P);
};
