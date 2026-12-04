// The screens: main menu, pause, load/save, settings (seven tabs), credits, report, confirmations.
#include "MJUi.h"
#include "MJCore.h"
#include "MJGameMode.h"
#include "MJMission.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/Clipping.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"

namespace
{
	FText OnOff(bool bValue) { return MJ::T(bValue ? TEXT("value.on") : TEXT("value.off")); }

	FMJItem BackItem(AMJHUD* Hud)
	{
		FMJItem Item;
		Item.Label = MJ::T(TEXT("menu.back"));
		Item.Help = MJ::T(TEXT("menu.back.help"));
		Item.OnActivate = [Hud]() { Hud->Back(); };
		return Item;
	}

	FMJItem Toggle(const TCHAR* Key, bool UMJUserSettings::* Field)
	{
		FMJItem Item;
		Item.Label = MJ::T(FString(Key));
		Item.Help = MJ::T(FString(Key) + TEXT(".help"));
		Item.Value = [Field]()
		{
			const UMJUserSettings* S = UMJUserSettings::Get();
			return OnOff(S ? S->*Field : false);
		};
		Item.OnAdjust = [Field](int32)
		{
			UMJUserSettings* S = UMJUserSettings::Get();
			if (!S) { return; }
			S->*Field = !(S->*Field);
			S->Commit();
		};
		return Item;
	}

	FMJItem Choice(const TCHAR* Key, int32 UMJUserSettings::* Field, TArray<int32> Values, TArray<FString> LabelKeys)
	{
		FMJItem Item;
		Item.Label = MJ::T(FString(Key));
		Item.Help = MJ::T(FString(Key) + TEXT(".help"));
		Item.Value = [Field, Values, LabelKeys]()
		{
			const UMJUserSettings* S = UMJUserSettings::Get();
			if (!S || Values.Num() == 0 || LabelKeys.Num() == 0) { return FText::GetEmpty(); }
			const int32 Index = FMath::Clamp(Values.IndexOfByKey(S->*Field), 0, LabelKeys.Num() - 1);
			return MJ::T(LabelKeys[Index]);
		};
		Item.OnAdjust = [Field, Values](int32 Direction)
		{
			UMJUserSettings* S = UMJUserSettings::Get();
			if (!S || Values.Num() == 0) { return; }
			const int32 Found = Values.IndexOfByKey(S->*Field);
			const int32 Index = Found == INDEX_NONE ? 0 : Found;
			S->*Field = Values[(Index + Direction + Values.Num()) % Values.Num()];
			S->Commit();
		};
		return Item;
	}

	FMJItem Slider(const TCHAR* Key, float UMJUserSettings::* Field, float Min, float Max, float Step, TFunction<FString(float)> Format)
	{
		FMJItem Item;
		Item.Label = MJ::T(FString(Key));
		Item.Help = MJ::T(FString(Key) + TEXT(".help"));
		Item.Value = [Field, Format, Min]()
		{
			const UMJUserSettings* S = UMJUserSettings::Get();
			return FText::FromString(Format(S ? S->*Field : Min));
		};
		Item.OnAdjust = [Field, Min, Max, Step](int32 Direction)
		{
			UMJUserSettings* S = UMJUserSettings::Get();
			if (!S || FMath::IsNearlyZero(Step)) { return; }
			S->*Field = FMath::Clamp(FMath::RoundToFloat((S->*Field + Direction * Step) / Step) * Step, Min, Max);
			S->Commit();
		};
		return Item;
	}

	FString Percent(float Value) { return FString::Printf(TEXT("%d %%"), FMath::RoundToInt(Value * 100.0f)); }
	FString Times(float Value) { return FString::Printf(TEXT("× %.1f"), Value); }

	// Settings lists are painted by MJUi on top of the title once a tab has more rows than the screen.
	// That painter cannot be edited in this pass, so a panel above it redraws the page inside a fixed window.
	struct FMJSettingsPane
	{
		float PaneScale = 1.0f;
		float LabelX = 130.0f;
		float TabsTop = 250.0f;
		float RowPitch = 44.0f;
		float PanelLeft = 102.0f;
		float PanelTop = 304.0f;
		float PanelRight = 1310.0f;
		float PanelBottom = 930.0f;
		float ViewTop = 312.0f;
		float ViewH = 610.0f;
		float ClipLeft = 106.0f;
		float ClipRight = 1260.0f;
		float BarX = 1284.0f;
		float BarW = 8.0f;
		float ValueX = 470.0f;
		float Value2X = 760.0f;
		float HelpY = 942.0f;
		float HintY = 1022.0f;
		float CoverRight = 1310.0f;
		float Feather = 160.0f;
		float ContentH = 0.0f;
		float MaxScroll = 0.0f;
		TArray<FVector2D> TabSpans;
	};

	float MJScreensSettings_TextWidth(const FString& String, int32 Weight, float FontSize, float PaneScale)
	{
		if (String.IsEmpty() || !FSlateApplication::IsInitialized())
		{
			return String.Len() * FontSize * 0.45f * PaneScale;
		}
		const TSharedRef<FSlateFontMeasure> Service = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		return Service->Measure(String, MJStyle::Font(Weight, FontSize * 0.75f * PaneScale)).X;
	}

	FMJSettingsPane MJScreensSettings_Pane(const FMJScreen& Screen, float PaneScale, float SizeX)
	{
		FMJSettingsPane Pane;
		Pane.PaneScale = PaneScale;
		Pane.LabelX = 130.0f;
		Pane.TabsTop = 250.0f;
		Pane.RowPitch = 44.0f * PaneScale;
		Pane.ValueX = 470.0f;
		Pane.Value2X = 760.0f;
		Pane.HintY = 1080.0f - 58.0f;
		// Room for two wrapped help lines under the window, above the navigation hint.
		const float HelpRoom = 68.0f * PaneScale;
		Pane.PanelTop = Pane.TabsTop + 34.0f * PaneScale + 22.0f;
		Pane.PanelBottom = Pane.HintY - 18.0f - HelpRoom;
		Pane.PanelLeft = Pane.LabelX - 28.0f;
		Pane.PanelRight = FMath::Min(SizeX - 36.0f, Pane.LabelX + 1180.0f);
		if (Pane.PanelRight < Pane.PanelLeft + 420.0f)
		{
			Pane.PanelRight = Pane.PanelLeft + 420.0f;
		}
		Pane.ViewTop = Pane.PanelTop + 8.0f;
		Pane.ViewH = FMath::Max(Pane.RowPitch, Pane.PanelBottom - 8.0f - Pane.ViewTop);
		Pane.BarW = 8.0f;
		Pane.BarX = Pane.PanelRight - 22.0f;
		Pane.ClipLeft = Pane.PanelLeft + 4.0f;
		Pane.ClipRight = Pane.BarX - 10.0f;
		Pane.HelpY = Pane.PanelBottom + 12.0f;
		Pane.CoverRight = Pane.PanelRight;
		Pane.Feather = FMath::Clamp(SizeX - Pane.CoverRight, 0.0f, 170.0f);
		float CursorX = Pane.LabelX;
		for (const FText& TabLabel : Screen.Tabs)
		{
			const float TabWidth = MJScreensSettings_TextWidth(TabLabel.ToString(), 1, 21.0f, PaneScale);
			Pane.TabSpans.Add(FVector2D(CursorX, CursorX + TabWidth));
			CursorX += TabWidth + 34.0f;
		}
		Pane.ContentH = Screen.Items.Num() * Pane.RowPitch;
		Pane.MaxScroll = FMath::Max(0.0f, Pane.ContentH - Pane.ViewH);
		return Pane;
	}

	FMJSettingsPane MJScreensSettings_From(const FGeometry& Geo, const FMJScreen& Screen, float& OutUnits)
	{
		OutUnits = Geo.GetLocalSize().Y / 1080.0f;
		const float SizeX = OutUnits > KINDA_SMALL_NUMBER ? Geo.GetLocalSize().X / OutUnits : 1920.0f;
		const UMJUserSettings* User = UMJUserSettings::Get();
		return MJScreensSettings_Pane(Screen, User ? User->TextScale() : 1.0f, SizeX);
	}

	void MJScreensSettings_Thumb(const FMJSettingsPane& Pane, float ListScroll, float& OutY, float& OutH)
	{
		const float Shown = Pane.ContentH <= Pane.ViewH ? 1.0f : Pane.ViewH / FMath::Max(Pane.ContentH, 1.0f);
		OutH = FMath::Clamp(Pane.ViewH * Shown, FMath::Min(36.0f, Pane.ViewH), Pane.ViewH);
		const float Travel = FMath::Max(0.0f, Pane.ViewH - OutH);
		const float Along = Pane.MaxScroll > 0.0f ? FMath::Clamp(ListScroll / Pane.MaxScroll, 0.0f, 1.0f) : 0.0f;
		OutY = Pane.ViewTop + Travel * Along;
	}

	bool MJScreensSettings_RowOn(const FMJEntry& Entry, int32 RowIndex)
	{
		return Entry.Screen.Items.IsValidIndex(RowIndex) && Entry.Screen.Items[RowIndex].bEnabled;
	}
}

/** Fixed window for the settings rows. Sits above the stock screen paint, which this pass must not edit. */
class SMJSettingsListPanel : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SMJSettingsListPanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, AMJHUD* InOwner);
	virtual ~SMJSettingsListPanel() override;

	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(1920.0, 1080.0); }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

private:
	bool TickPanel(float DeltaSeconds);
	bool OpenOn(AMJHUD*& Hud) const;
	void KeepRow(FMJEntry& Entry, const FMJSettingsPane& Pane, float& ListScroll) const;
	int32 RowAt(const FMJSettingsPane& Pane, float ListScroll, const FVector2D& Point) const;
	int32 TabAt(const FMJSettingsPane& Pane, const FVector2D& Point) const;

	TWeakObjectPtr<AMJHUD> Owner;
	FTSTicker::FDelegateHandle TickHandle;
	mutable int32 SeenRow = INDEX_NONE;
	mutable int32 SeenTab = INDEX_NONE;
	mutable float SeenScale = -1.0f;
	mutable bool bPointerChose = false;
	bool bBarDrag = false;
	float BarGrab = 0.0f;
};

static TSharedPtr<SMJSettingsListPanel> MJScreens_ListPanel;
static TWeakObjectPtr<AMJHUD> MJScreens_ListOwner;

static void MJScreensSettings_Ensure(AMJHUD* Hud)
{
	if (!Hud || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	if (MJScreens_ListPanel.IsValid() && MJScreens_ListOwner.Get() == Hud)
	{
		MJScreens_ListPanel->SetVisibility(EVisibility::Visible);
		return;
	}
	if (MJScreens_ListPanel.IsValid())
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(MJScreens_ListPanel.ToSharedRef());
		MJScreens_ListPanel.Reset();
	}
	MJScreens_ListOwner = Hud;
	MJScreens_ListPanel = SNew(SMJSettingsListPanel, Hud);
	GEngine->GameViewport->AddViewportWidgetContent(MJScreens_ListPanel.ToSharedRef(), 80);
}

void SMJSettingsListPanel::Construct(const FArguments& InArgs, AMJHUD* InOwner)
{
	(void)InArgs;
	Owner = InOwner;
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("MJSettingsListPanel"), 0.0f, [this](float DeltaSeconds)
	{
		return TickPanel(DeltaSeconds);
	});
}

SMJSettingsListPanel::~SMJSettingsListPanel()
{
	if (TickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		TickHandle.Reset();
	}
}

bool SMJSettingsListPanel::TickPanel(float DeltaSeconds)
{
	(void)DeltaSeconds;
	AMJHUD* Hud = Owner.Get();
	if (!Hud)
	{
		SetVisibility(EVisibility::Collapsed);
		return true;
	}
	const bool bSettings = Hud->TopId() == TEXT("Settings");
	SetVisibility(bSettings ? EVisibility::Visible : EVisibility::Collapsed);
	if (!bSettings)
	{
		bBarDrag = false;
		SeenRow = INDEX_NONE;
		SeenTab = INDEX_NONE;
	}
	return true;
}

bool SMJSettingsListPanel::OpenOn(AMJHUD*& Hud) const
{
	Hud = Owner.Get();
	return Hud && Hud->TopId() == TEXT("Settings") && Hud->Top();
}

void SMJSettingsListPanel::KeepRow(FMJEntry& Entry, const FMJSettingsPane& Pane, float& ListScroll) const
{
	const int32 ItemCount = Entry.Screen.Items.Num();
	const bool bMoved = Entry.Selected != SeenRow || Entry.Screen.Tab != SeenTab || !FMath::IsNearlyEqual(SeenScale, Pane.PaneScale);
	if (!bBarDrag && !bPointerChose && bMoved && ItemCount > 0)
	{
		const int32 SafeRow = FMath::Clamp(Entry.Selected, 0, ItemCount - 1);
		const float RowTop = SafeRow * Pane.RowPitch;
		const float RowBottom = RowTop + Pane.RowPitch;
		if (RowTop < ListScroll)
		{
			ListScroll = RowTop;
		}
		else if (RowBottom > ListScroll + Pane.ViewH)
		{
			ListScroll = RowBottom - Pane.ViewH;
		}
	}
	bPointerChose = false;
	SeenRow = Entry.Selected;
	SeenTab = Entry.Screen.Tab;
	SeenScale = Pane.PaneScale;
	ListScroll = FMath::Clamp(ListScroll, 0.0f, Pane.MaxScroll);
	Entry.Scroll = ListScroll;
}

int32 SMJSettingsListPanel::RowAt(const FMJSettingsPane& Pane, float ListScroll, const FVector2D& Point) const
{
	if (Point.Y < Pane.ViewTop || Point.Y >= Pane.ViewTop + Pane.ViewH || Point.X < Pane.ClipLeft || Point.X > Pane.ClipRight)
	{
		return INDEX_NONE;
	}
	const int32 RowIndex = FMath::FloorToInt((Point.Y - Pane.ViewTop + ListScroll) / FMath::Max(Pane.RowPitch, 1.0f));
	return RowIndex;
}

int32 SMJSettingsListPanel::TabAt(const FMJSettingsPane& Pane, const FVector2D& Point) const
{
	if (Point.Y < Pane.TabsTop - 8.0f || Point.Y > Pane.TabsTop + 46.0f)
	{
		return INDEX_NONE;
	}
	for (int32 TabIndex = 0; TabIndex < Pane.TabSpans.Num(); ++TabIndex)
	{
		if (Point.X >= Pane.TabSpans[TabIndex].X - 10.0f && Point.X <= Pane.TabSpans[TabIndex].Y + 10.0f)
		{
			return TabIndex;
		}
	}
	return INDEX_NONE;
}

int32 SMJSettingsListPanel::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	(void)Args;
	(void)MyCullingRect;
	(void)InWidgetStyle;
	(void)bParentEnabled;
	AMJHUD* Hud = nullptr;
	if (!OpenOn(Hud) || AllottedGeometry.GetLocalSize().Y < 1.0f)
	{
		return LayerId;
	}
	FMJEntry* Entry = Hud->Top();
	float Units = 1.0f;
	const FMJSettingsPane Pane = MJScreensSettings_From(AllottedGeometry, Entry->Screen, Units);
	float ListScroll = Entry->Scroll;
	KeepRow(*Entry, Pane, ListScroll);

	FMJPainter Painter{ OutDrawElements, AllottedGeometry, LayerId, Units, Pane.PaneScale, FVector2D(AllottedGeometry.GetLocalSize().X / FMath::Max(Units, KINDA_SMALL_NUMBER), 1080.0) };
	const FLinearColor Night(MJStyle::Night.R, MJStyle::Night.G, MJStyle::Night.B, 1.0f);
	Painter.Box(FVector2D(0.0f, 0.0f), FVector2D(Pane.CoverRight, Painter.Size.Y), Night);
	if (Pane.Feather > 1.0f)
	{
		const int32 FeatherSteps = 8;
		const float Strip = Pane.Feather / FeatherSteps;
		for (int32 Step = 0; Step < FeatherSteps; ++Step)
		{
			const float Alpha = 1.0f - (Step + 0.5f) / FeatherSteps;
			Painter.Box(FVector2D(Pane.CoverRight + Step * Strip, 0.0f), FVector2D(Strip + 1.0f, Painter.Size.Y), FLinearColor(Night.R, Night.G, Night.B, Alpha));
		}
	}
	++Painter.Layer;

	const FMJScreen& Screen = Entry->Screen;
	if (!Screen.Title.IsEmpty())
	{
		Painter.Text(FVector2D(Pane.LabelX, 150.0f), Screen.Title.ToString(), 2, 54.0f, MJStyle::Ink);
	}
	for (int32 TabIndex = 0; TabIndex < Screen.Tabs.Num() && TabIndex < Pane.TabSpans.Num(); ++TabIndex)
	{
		const bool bActive = TabIndex == Screen.Tab;
		Painter.Text(FVector2D(Pane.TabSpans[TabIndex].X, Pane.TabsTop), Screen.Tabs[TabIndex].ToString(), 1, 21.0f, bActive ? MJStyle::Ink : MJStyle::Dim);
		if (bActive)
		{
			Painter.Box(FVector2D(Pane.TabSpans[TabIndex].X, Pane.TabsTop + 34.0f * Pane.PaneScale), FVector2D(Pane.TabSpans[TabIndex].Y - Pane.TabSpans[TabIndex].X, 3.0f), MJStyle::Accent);
		}
	}
	++Painter.Layer;

	const FVector2D PanelPos(Pane.PanelLeft, Pane.PanelTop);
	const FVector2D PanelSize(Pane.PanelRight - Pane.PanelLeft, Pane.PanelBottom - Pane.PanelTop);
	Painter.Box(PanelPos - FVector2D(1.0f, 1.0f), PanelSize + FVector2D(2.0f, 2.0f), FLinearColor(1.0f, 1.0f, 1.0f, 0.16f));
	Painter.Box(PanelPos, PanelSize, FLinearColor(0.025f, 0.023f, 0.022f, 1.0f));
	Painter.Box(PanelPos, FVector2D(3.0f, PanelSize.Y), MJStyle::Accent);
	++Painter.Layer;

	const FVector2D ClipPos(Pane.ClipLeft, Pane.ViewTop);
	const FVector2D ClipSize(FMath::Max(1.0f, Pane.ClipRight - Pane.ClipLeft), Pane.ViewH);
	FSlateClippingZone ClipZone(AllottedGeometry.ToPaintGeometry(FVector2f(ClipSize * Units), FSlateLayoutTransform(FVector2f(ClipPos * Units))));
	ClipZone.SetAlwaysClip(true);
	OutDrawElements.PushClip(ClipZone);
	for (int32 RowIndex = 0; RowIndex < Screen.Items.Num(); ++RowIndex)
	{
		const float RowY = Pane.ViewTop + RowIndex * Pane.RowPitch - ListScroll;
		if (RowY + Pane.RowPitch < Pane.ViewTop || RowY > Pane.ViewTop + Pane.ViewH)
		{
			continue;
		}
		const FMJItem& Item = Screen.Items[RowIndex];
		const bool bSelected = RowIndex == Entry->Selected;
		const float Shift = bSelected ? 16.0f : 0.0f;
		const bool bGrey = !Item.bEnabled || Item.bLocked;
		FLinearColor Colour = bGrey ? FLinearColor(0.42f, 0.41f, 0.4f, bGrey ? 0.6f : 1.0f) : (bSelected ? MJStyle::Ink : MJStyle::Dim);
		if (bSelected)
		{
			Painter.Box(FVector2D(Pane.LabelX - 22.0f, RowY + 3.0f), FVector2D(5.0f, Pane.RowPitch - 12.0f), MJStyle::Accent);
			const float HighlightW = FMath::Max(40.0f, Pane.ClipRight - (Pane.LabelX - 17.0f));
			Painter.Box(FVector2D(Pane.LabelX - 17.0f, RowY + 3.0f), FVector2D(HighlightW, Pane.RowPitch - 12.0f), FLinearColor(1.0f, 1.0f, 1.0f, 0.045f));
		}
		Painter.Text(FVector2D(Pane.LabelX + Shift, RowY + 4.0f), Item.Label.ToString(), bSelected ? 2 : 1, 26.0f, Colour);
		if (Item.bLocked)
		{
			const float LabelW = Painter.Measure(Item.Label.ToString(), bSelected ? 2 : 1, 26.0f).X;
			const FVector2D Lock(Pane.LabelX + Shift + LabelW + 16.0f, RowY + 9.0f);
			Painter.Lines({ Lock + FVector2D(2.0f, 8.0f), Lock + FVector2D(2.0f, 3.0f), Lock + FVector2D(5.0f, 0.0f), Lock + FVector2D(9.0f, 0.0f), Lock + FVector2D(12.0f, 3.0f), Lock + FVector2D(12.0f, 8.0f) }, Colour, 2.0f);
			Painter.Box(Lock + FVector2D(-1.0f, 8.0f), FVector2D(16.0f, 12.0f), Colour);
		}
		if (Item.Value)
		{
			const bool bColumn = bSelected && Item.Value2 && Entry->Column == 0;
			FString Value = Item.Value().ToString();
			if (bSelected && Item.OnAdjust) { Value = TEXT("‹  ") + Value + TEXT("  ›"); }
			FLinearColor ValueColour = (bSelected && (!Item.Value2 || bColumn)) ? MJStyle::Accent : Colour;
			ValueColour.A = Colour.A;
			Painter.Text(FVector2D(Pane.LabelX + Pane.ValueX, RowY + 6.0f), Value, 1, 23.0f, ValueColour);
		}
		if (Item.Value2)
		{
			FLinearColor ValueColour = (bSelected && Entry->Column == 1) ? MJStyle::Accent : Colour;
			ValueColour.A = Colour.A;
			Painter.Text(FVector2D(Pane.LabelX + Pane.Value2X, RowY + 6.0f), Item.Value2().ToString(), 1, 23.0f, ValueColour);
		}
	}
	OutDrawElements.PopClip();
	++Painter.Layer;

	float ThumbY = Pane.ViewTop;
	float ThumbH = Pane.ViewH;
	MJScreensSettings_Thumb(Pane, ListScroll, ThumbY, ThumbH);
	Painter.Box(FVector2D(Pane.BarX, Pane.ViewTop), FVector2D(Pane.BarW, Pane.ViewH), FLinearColor(1.0f, 1.0f, 1.0f, 0.14f));
	Painter.Box(FVector2D(Pane.BarX, ThumbY), FVector2D(Pane.BarW, ThumbH), bBarDrag ? MJStyle::Accent : FLinearColor(MJStyle::Accent.R, MJStyle::Accent.G, MJStyle::Accent.B, 0.85f));

	if (Screen.Items.IsValidIndex(Entry->Selected))
	{
		const FMJItem& Chosen = Screen.Items[Entry->Selected];
		const float HelpW = FMath::Min(980.0f, Pane.PanelRight - Pane.LabelX - 36.0f);
		Painter.Wrapped(FVector2D(Pane.LabelX, Pane.HelpY), HelpW, Chosen.Help.ToString(), 0, 19.0f, MJStyle::Dim);
	}
	const FString Hints = Hud->Capture() == EMJCapture::Listening ? MJ::S(TEXT("menu.hints.capture")) : MJ::S(TEXT("menu.hints.tabs"));
	Painter.Text(FVector2D(Pane.LabelX, Pane.HintY), Hints, 0, 16.0f, FLinearColor(0.5f, 0.49f, 0.47f, 0.9f));

	if (Hud->FadeAlpha() > 0.003f)
	{
		// Only the plate this panel redrew. The rest of the view already carries the screen fade.
		++Painter.Layer;
		Painter.Box(FVector2D(0.0f, 0.0f), FVector2D(Pane.CoverRight + Pane.Feather, Painter.Size.Y), FLinearColor(0.0f, 0.0f, 0.0f, Hud->FadeAlpha()));
	}
	return Painter.Layer + 1;
}

FReply SMJSettingsListPanel::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	AMJHUD* Hud = nullptr;
	if (!OpenOn(Hud))
	{
		SetVisibility(EVisibility::Collapsed);
		return FReply::Unhandled();
	}
	FMJEntry* Entry = Hud->Top();
	float Units = 1.0f;
	const FMJSettingsPane Pane = MJScreensSettings_From(MyGeometry, Entry->Screen, Units);
	Entry->Scroll = FMath::Clamp(Entry->Scroll - MouseEvent.GetWheelDelta() * Pane.RowPitch, 0.0f, Pane.MaxScroll);
	return FReply::Handled();
}

FReply SMJSettingsListPanel::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	AMJHUD* Hud = nullptr;
	if (!OpenOn(Hud))
	{
		SetVisibility(EVisibility::Collapsed);
		return FReply::Unhandled();
	}
	FMJEntry* Entry = Hud->Top();
	float Units = 1.0f;
	const FMJSettingsPane Pane = MJScreensSettings_From(MyGeometry, Entry->Screen, Units);
	const FVector2D Point = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()) / FMath::Max(Units, KINDA_SMALL_NUMBER);
	if (bBarDrag)
	{
		float ThumbY = 0.0f;
		float ThumbH = 0.0f;
		MJScreensSettings_Thumb(Pane, Entry->Scroll, ThumbY, ThumbH);
		const float Travel = FMath::Max(1.0f, Pane.ViewH - ThumbH);
		const float Along = (Point.Y - BarGrab - Pane.ViewTop) / Travel;
		Entry->Scroll = FMath::Clamp(Along, 0.0f, 1.0f) * Pane.MaxScroll;
		return FReply::Handled();
	}
	if (MouseEvent.GetCursorDelta().IsNearlyZero() || Hud->Capture() == EMJCapture::Listening)
	{
		return FReply::Handled();
	}
	MJ::NoteDevice(false);
	const int32 RowIndex = RowAt(Pane, Entry->Scroll, Point);
	if (MJScreensSettings_RowOn(*Entry, RowIndex))
	{
		const int32 Column = (Entry->Screen.Items[RowIndex].Value2 && Point.X >= Pane.LabelX + Pane.Value2X - 20.0f) ? 1 : 0;
		bPointerChose = true;
		Hud->Hover(RowIndex, Column);
	}
	return FReply::Handled();
}

FReply SMJSettingsListPanel::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	AMJHUD* Hud = nullptr;
	if (!OpenOn(Hud))
	{
		SetVisibility(EVisibility::Collapsed);
		return FReply::Unhandled();
	}
	const FKey Button = MouseEvent.GetEffectingButton();
	if (Hud->Capture() == EMJCapture::Listening)
	{
		Hud->KeyCaptured(Button);
		return FReply::Handled();
	}
	FMJEntry* Entry = Hud->Top();
	float Units = 1.0f;
	const FMJSettingsPane Pane = MJScreensSettings_From(MyGeometry, Entry->Screen, Units);
	const FVector2D Point = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()) / FMath::Max(Units, KINDA_SMALL_NUMBER);
	MJ::NoteDevice(false);

	const int32 TabIndex = TabAt(Pane, Point);
	if (TabIndex != INDEX_NONE)
	{
		bPointerChose = true;
		Hud->SelectTab(TabIndex);
		return FReply::Handled();
	}

	float ThumbY = 0.0f;
	float ThumbH = 0.0f;
	MJScreensSettings_Thumb(Pane, Entry->Scroll, ThumbY, ThumbH);
	const bool bOnBar = Point.X >= Pane.BarX - 8.0f && Point.X <= Pane.BarX + Pane.BarW + 8.0f && Point.Y >= Pane.ViewTop && Point.Y <= Pane.ViewTop + Pane.ViewH;
	if (bOnBar && Button == EKeys::LeftMouseButton)
	{
		if (Point.Y >= ThumbY && Point.Y <= ThumbY + ThumbH)
		{
			bBarDrag = true;
			BarGrab = Point.Y - ThumbY;
			return FReply::Handled().CaptureMouse(AsShared());
		}
		const float Travel = FMath::Max(1.0f, Pane.ViewH - ThumbH);
		const float Along = (Point.Y - Pane.ViewTop - ThumbH * 0.5f) / Travel;
		Entry->Scroll = FMath::Clamp(Along, 0.0f, 1.0f) * Pane.MaxScroll;
		return FReply::Handled();
	}

	const int32 RowIndex = RowAt(Pane, Entry->Scroll, Point);
	if (MJScreensSettings_RowOn(*Entry, RowIndex))
	{
		const int32 Column = (Entry->Screen.Items[RowIndex].Value2 && Point.X >= Pane.LabelX + Pane.Value2X - 20.0f) ? 1 : 0;
		bPointerChose = true;
		Hud->Hover(RowIndex, Column);
		const FMJItem& Item = Entry->Screen.Items[RowIndex];
		if (Item.OnAdjust && !Item.OnActivate && !Item.OnActivateColumn)
		{
			Hud->Adjust(Button == EKeys::RightMouseButton ? -1 : 1);
		}
		else if (Button == EKeys::LeftMouseButton)
		{
			Hud->Activate();
		}
	}
	else if (Button == EKeys::RightMouseButton)
	{
		Hud->Back();
		if (Hud->TopId() != TEXT("Settings"))
		{
			SetVisibility(EVisibility::Collapsed);
		}
	}
	return FReply::Handled();
}

FReply SMJSettingsListPanel::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	(void)MyGeometry;
	if (bBarDrag && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		bBarDrag = false;
		return FReply::Handled().ReleaseMouseCapture();
	}
	return FReply::Unhandled();
}

namespace
{
	FString SlotLabel(int32 Index)
	{
		if (Index == MJSaves::QuickSlot) { return MJ::S(TEXT("save.quick")); }
		if (Index == MJSaves::AutoSlot) { return MJ::S(TEXT("save.auto")); }
		return MJ::TF(TEXT("save.slot"), { FString::FromInt(Index) }).ToString();
	}
}

// ---------------------------------------------------------------------------------------------

void AMJHUD::OpenMain()
{
	MJStyle::PreloadOdette();
	CloseAll();
	Push([this]() { return BuildMain(); });
}

void AMJHUD::OpenPause()
{
	CloseAll();
	Push([this]() { return BuildPause(); });
}

void AMJHUD::OpenReport()
{
	CloseAll();
	Push([this]() { return BuildReport(); });
}

void AMJHUD::OpenCredits()
{
	Push([this]() { return BuildCredits(); });
}

void AMJHUD::OpenSettings(EMJSettingsTab Tab)
{
	SettingsTab = Tab;
	Push([this]() { return BuildSettings(); });
	MJScreensSettings_Ensure(this);
}

void AMJHUD::OpenConfirm(FText Question, FText Detail, FText YesLabel, TFunction<void()> OnYes)
{
	Push([this, Question, Detail, YesLabel, OnYes]() { return BuildConfirm(Question, Detail, YesLabel, OnYes); });
}

void AMJHUD::OpenConfirmLeave()
{
	const AMJGameMode* GameMode = Game();
	if (!GameMode || !GameMode->Mission)
	{
		return;
	}
	const FMJFacts& F = GameMode->Mission->Facts;
	const FText Detail = MJ::TF(TEXT("confirm.leave.detail"), { FString::FromInt(F.DrillCount()), FString::FromInt(F.HubCount()) });
	OpenConfirm(MJ::T(TEXT("confirm.leave")), Detail, MJ::T(TEXT("confirm.leave.yes")), [this]()
	{
		CloseAll();
		if (AMJGameMode* G = Game()) { G->Depart(); }
	});
}

FMJScreen AMJHUD::BuildMain()
{
	FMJScreen S;
	S.Id = TEXT("Main");
	S.Title = MJ::T(TEXT("menu.main.title"));
	S.Subtitle = MJ::T(TEXT("menu.main.subtitle"));
	const bool bAny = MJSaves::Any();
	const int32 Recent = MJSaves::MostRecent();

	if (bAny && Recent >= 0)
	{
		FMJItem Continue;
		Continue.Label = MJ::T(TEXT("menu.continue"));
		Continue.Help = MJ::TF(TEXT("menu.continue.help"), { MJSaves::Describe(Recent).ToString() });
		Continue.OnActivate = [this, Recent]()
		{
			Toast(MJSaves::Describe(Recent));
			if (AMJGameMode* G = Game()) { G->LoadSlot(Recent); }
		};
		S.Items.Add(Continue);
	}
	FMJItem New;
	New.Label = MJ::T(TEXT("menu.new"));
	New.Help = MJ::T(TEXT("menu.new.help"));
	New.OnActivate = [this]() { OpenNewGame(); };
	S.Items.Add(New);
	
	// Co-op Online (P1.6): locked, nothing behind it; the company card shows on hover.
	FMJItem Coop;
	Coop.Label = MJ::T(TEXT("menu.coop"));
	Coop.Help = MJ::T(TEXT("menu.coop.help"));
	Coop.bLocked = true;
	S.Items.Add(Coop);
	
	FMJItem Load;
	Load.Label = MJ::T(TEXT("menu.load"));
	Load.Help = MJ::T(bAny ? TEXT("menu.load.help") : TEXT("menu.load.none"));
	Load.bEnabled = bAny;
	Load.OnActivate = [this]() { Push([this]() { return BuildLoad(); }); };
	S.Items.Add(Load);

	FMJItem Settings;
	Settings.Label = MJ::T(TEXT("menu.settings"));
	Settings.Help = MJ::T(TEXT("menu.settings.help"));
	Settings.OnActivate = [this]() { OpenSettings(EMJSettingsTab::Language); };
	S.Items.Add(Settings);

	FMJItem Credits;
	Credits.Label = MJ::T(TEXT("menu.credits"));
	Credits.Help = MJ::T(TEXT("menu.credits.help"));
	Credits.OnActivate = [this]() { Push([this]() { return BuildCredits(); }); };
	S.Items.Add(Credits);

	FMJItem Quit;
	Quit.Label = MJ::T(TEXT("menu.quit"));
	Quit.Help = MJ::T(TEXT("menu.quit.help"));
	Quit.OnActivate = [this]()
	{
		OpenConfirm(MJ::T(TEXT("confirm.quit")), FText::GetEmpty(), MJ::T(TEXT("menu.quit")), [this]() { if (AMJGameMode* G = Game()) { G->QuitGame(); } });
	};
	S.Items.Add(Quit);
	S.OnBack = []() {}; // nothing behind the main menu
	return S;
}

void AMJHUD::OpenNewGame()
{
	// Every new game asks for its mode; the one from the settings is the one already lit.
	Push([this]() { return BuildNewGame(); });
	if (const UMJUserSettings* Settings = UMJUserSettings::Get()) { Top()->Selected = FMath::Clamp(Settings->Difficulty, 0, 2); }
}

FMJScreen AMJHUD::BuildNewGame()
{
	// The choice of mode (brief 3.2, point 32): three pictures, the company's own words. The choice becomes the setting.
	FMJScreen S;
	S.Id = TEXT("NewGame");
	S.Title = MJ::T(TEXT("mode.title"));
	S.Subtitle = MJ::T(TEXT("mode.subtitle"));
	S.bCards = true;
	static const TCHAR* Keys[3] = { TEXT("exploration"), TEXT("survival"), TEXT("extreme") };
	for (int32 i = 0; i < 3; ++i)
	{
		FMJItem Mode;
		Mode.Label = MJ::T(*FString::Printf(TEXT("value.%s"), Keys[i]));
		Mode.Tag = MJ::T(*FString::Printf(TEXT("mode.%s.tag"), Keys[i]));
		Mode.Help = MJ::T(*FString::Printf(TEXT("mode.%s.help"), Keys[i]));
		Mode.Note = MJ::T(*FString::Printf(TEXT("mode.%s.note"), Keys[i]));
		Mode.Image = FString::Printf(TEXT("M_%s"), Keys[i]);
		Mode.Rating = i + 1;
		Mode.OnActivate = [this, i]()
		{
			if (UMJUserSettings* Settings = UMJUserSettings::Get()) { Settings->Difficulty = i; Settings->Commit(); }
			if (AMJGameMode* G = Game()) { G->NewGame(); }
		};
		S.Items.Add(Mode);
	}
	return S;
}

FMJScreen AMJHUD::BuildPause()
{
	FMJScreen S;
	S.Id = TEXT("Pause");
	S.Title = MJ::T(TEXT("pause.title"));
	S.bFullShade = true;
	AMJGameMode* GameMode = Game();
	S.Subtitle = GameMode ? GameMode->WhoWhereWhen() : FText::GetEmpty();
	S.OnBack = [this]() { if (AMJGameMode* G = Game()) { G->Resume(); } };

	FMJItem Resume;
	Resume.Label = MJ::T(TEXT("pause.resume"));
	Resume.Help = MJ::T(TEXT("pause.resume.help"));
	Resume.OnActivate = S.OnBack;
	S.Items.Add(Resume);

	FMJItem Save;
	Save.Label = MJ::T(TEXT("pause.save"));
	Save.Help = MJ::T(TEXT("pause.save.help"));
	Save.bEnabled = GameMode && GameMode->CanSave();
	Save.OnActivate = [this]() { Push([this]() { return BuildSave(); }); };
	S.Items.Add(Save);

	FMJItem Load;
	Load.Label = MJ::T(TEXT("menu.load"));
	Load.Help = MJ::T(MJSaves::Any() ? TEXT("menu.load.help") : TEXT("menu.load.none"));
	Load.bEnabled = MJSaves::Any();
	Load.OnActivate = [this]() { Push([this]() { return BuildLoad(); }); };
	S.Items.Add(Load);

	FMJItem Settings;
	Settings.Label = MJ::T(TEXT("menu.settings"));
	Settings.Help = MJ::T(TEXT("menu.settings.help"));
	Settings.OnActivate = [this]() { OpenSettings(EMJSettingsTab::Language); };
	S.Items.Add(Settings);

	FMJItem Main;
	Main.Label = MJ::T(TEXT("pause.main"));
	Main.Help = MJ::T(TEXT("pause.main.help"));
	Main.OnActivate = [this]()
	{
		OpenConfirm(MJ::T(TEXT("confirm.main")), MJ::T(TEXT("confirm.unsaved")), MJ::T(TEXT("pause.main")), [this]() { if (AMJGameMode* G = Game()) { G->ReturnToMenu(); } });
	};
	S.Items.Add(Main);

	FMJItem Quit;
	Quit.Label = MJ::T(TEXT("menu.quit"));
	Quit.Help = MJ::T(TEXT("menu.quit.help"));
	Quit.OnActivate = [this]()
	{
		OpenConfirm(MJ::T(TEXT("confirm.quit")), MJ::T(TEXT("confirm.unsaved")), MJ::T(TEXT("menu.quit")), [this]() { if (AMJGameMode* G = Game()) { G->QuitGame(); } });
	};
	S.Items.Add(Quit);
	return S;
}

FMJScreen AMJHUD::BuildLoad()
{
	FMJScreen S;
	S.Id = TEXT("Load");
	S.Title = MJ::T(TEXT("menu.load"));
	S.bFullShade = Game() && Game()->App() == EMJApp::Paused;
	// Quick, then the autosave, then the manual slots.
	for (const int32 i : { MJSaves::QuickSlot, MJSaves::AutoSlot, 1, 2, 3 })
	{
		FMJItem Item;
		Item.Label = FText::FromString(SlotLabel(i));
		Item.Help = MJ::T(TEXT("load.help"));
		Item.bEnabled = MJSaves::Exists(i);
		Item.Value = [i]() { return MJSaves::Describe(i); };
		Item.OnActivate = [this, i]() { if (AMJGameMode* G = Game()) { G->LoadSlot(i); } };
		S.Items.Add(Item);
	}
	S.Items.Add(BackItem(this));
	return S;
}

FMJScreen AMJHUD::BuildSave()
{
	FMJScreen S;
	S.Id = TEXT("Save");
	S.Title = MJ::T(TEXT("pause.save"));
	S.bFullShade = true;
	for (int32 i = 1; i <= MJSaves::NumManual; ++i)
	{
		FMJItem Item;
		Item.Label = FText::FromString(SlotLabel(i));
		Item.Help = MJ::T(TEXT("save.help"));
		Item.Value = [i]() { return MJSaves::Describe(i); };
		Item.OnActivate = [this, i]()
		{
			auto Write = [this, i]()
			{
				if (AMJGameMode* G = Game()) { G->SaveSlot(i); }
				Rebuild();
			};
			if (MJSaves::Exists(i))
			{
				OpenConfirm(MJ::T(TEXT("confirm.overwrite")), MJSaves::Describe(i), MJ::T(TEXT("confirm.overwrite.yes")), [this, Write]() { Pop(); Write(); });
			}
			else
			{
				Write();
			}
		};
		S.Items.Add(Item);
	}
	S.Items.Add(BackItem(this));
	return S;
}

FMJScreen AMJHUD::BuildConfirm(FText Question, FText Detail, FText YesLabel, TFunction<void()> OnYes)
{
	FMJScreen S;
	S.Id = TEXT("Confirm");
	S.Title = Question;
	S.Subtitle = Detail;
	S.bFullShade = true;
	FMJItem No;
	No.Label = MJ::T(TEXT("confirm.no"));
	No.Help = MJ::T(TEXT("confirm.no.help"));
	No.OnActivate = [this]() { Pop(); };
	S.Items.Add(No);
	FMJItem Yes;
	Yes.Label = YesLabel;
	Yes.OnActivate = OnYes;
	S.Items.Add(Yes);
	return S;
}

FMJScreen AMJHUD::BuildCredits()
{
	FMJScreen S;
	S.Id = TEXT("Credits");
	S.Title = MJ::T(TEXT("menu.credits"));
	S.bFullShade = true;
	S.bAutoScroll = true;

	// Content/Data/Credits.txt holds two parts: [CREDITS] and [THANKS]. The text comes from the content sources.
	FString Raw;
	FFileHelper::LoadFileToString(Raw, *(MJ::DataDir() / TEXT("Credits.txt")));
	TArray<FString> Lines;
	Raw.ParseIntoArrayLines(Lines, false);
	TArray<FString> Parts[2];
	int32 Part = -1;
	for (const FString& Line : Lines)
	{
		const FString Trimmed = Line.TrimStartAndEnd();
		if (Trimmed.Equals(TEXT("[CREDITS]"), ESearchCase::IgnoreCase)) { Part = 0; continue; }
		if (Trimmed.Equals(TEXT("[THANKS]"), ESearchCase::IgnoreCase)) { Part = 1; continue; }
		if (Part >= 0) { Parts[Part].Add(Trimmed); }
	}
	const TCHAR* Headings[2] = { TEXT("credits.heading.credits"), TEXT("credits.heading.thanks") };
	bool bLong = false;
	for (int32 i = 0; i < 2; ++i)
	{
		S.Body.Add(TEXT("# ") + MJ::S(Headings[i]));
		const bool bEmpty = !Parts[i].ContainsByPredicate([](const FString& L) { return !L.IsEmpty(); });
		if (bEmpty)
		{
			S.Body.Add(MJ::S(TEXT("credits.pending")));
		}
		else
		{
			S.Body.Append(Parts[i]);
			bLong = bLong || Parts[i].Num() > 8;
		}
		S.Body.Add(TEXT(""));
	}
	S.bAutoScroll = bLong;
	// Our films, in the video player (MJMovie.cpp); Esc brings the player back to this page.
	FMJItem FilmItem;
	FilmItem.Label = MJ::T(TEXT("menu.film.credits"));
	FilmItem.Help = MJ::T(TEXT("menu.film.credits.help"));
	FilmItem.OnActivate = [this]() { OpenMovie({ TEXT("credits_v3_1080p_web.mp4") }, MJMovie::EUse::Player, true, nullptr); };
	S.Items.Add(FilmItem);
	FMJItem Ad;
	Ad.Label = MJ::T(TEXT("menu.film.ad"));
	Ad.Help = MJ::T(TEXT("menu.film.ad.help"));
	Ad.OnActivate = [this]() { OpenMovie({ TEXT("garfield_ad_v7_1080p_web.mp4") }, MJMovie::EUse::Player, true, nullptr); };
	S.Items.Add(Ad);
	S.Items.Add(BackItem(this));
	return S;
}

FMJScreen AMJHUD::BuildReport()
{
	FMJScreen S;
	S.Id = TEXT("Report");
	S.Title = MJ::T(TEXT("report.title"));
	S.Subtitle = MJ::T(TEXT("report.subtitle"));
	S.bFullShade = true;
	const AMJGameMode* GameMode = Game();
	const FMJFacts F = (GameMode && GameMode->Mission) ? GameMode->Mission->Facts : FMJFacts();

	// The score sheet (brief 3.2, 24h): a verdict, then what was done and what could have been, in grey, and a total.
	auto Clock = [](float Seconds) { const int32 T = FMath::Max(0, FMath::RoundToInt(Seconds)); return FString::Printf(TEXT("%d:%02d"), T / 60, T % 60); };
	struct FLine { FString Text; int32 Points; bool bDone; };
	TArray<FLine> Lines;
	const float Delivered = FMath::Max(0.0f, F.ShipFuel - F.ShipStart);
	Lines.Add({ MJ::TF(TEXT("report.l.fuel"), { FString::FromInt(FMath::RoundToInt(Delivered)) }).ToString(), FMath::RoundToInt(Delivered), Delivered >= 1.0f });
	for (int32 i = 0; i < 2; ++i) { Lines.Add({ MJ::TF(TEXT("report.l.refinery"), { FString::FromInt(i + 1) }).ToString(), 50, ((F.RefineryVisits >> i) & 1) != 0 }); }
	for (int32 i = 0; i < 2; ++i) { Lines.Add({ MJ::TF(TEXT("report.l.drill"), { FString::FromInt(i + 1) }).ToString(), 75, F.HasDrill(i) }); }
	for (int32 i = 0; i < MJIds::NumBuilds; ++i) { Lines.Add({ MJ::TF(TEXT("report.l.build"), { MJ::S(FString::Printf(TEXT("build.%s"), MJIds::Builds[i].Id)) }).ToString(), 60, F.IsBuilt(i) }); }
	for (int32 i = 0; i < F.Robots.Num(); ++i) { Lines.Add({ MJ::TF(TEXT("report.l.robot"), { MJ::RobotNumber(i) }).ToString(), 40, F.Robots[i].Link == 2 }); }
	Lines.Add({ MJ::TF(TEXT("report.l.gear"), { FString::FromInt(F.GearCount()) }).ToString(), 15 * F.GearCount(), F.GearCount() >= 4 });
	int32 Optional = 0;
	for (const FLine& Line : Lines) { if (Line.bDone && &Line != &Lines[0]) { Optional += Line.Points; } }
	const bool bLeft = F.bDeparted;
	Lines.Add({ MJ::S(TEXT("report.l.liftoff")), 500, bLeft });
	// No countdown anywhere (brief 3.35, decision 4): the old "time left on the window" line is gone from the sheet.
	int32 Total = 0;
	for (const FLine& Line : Lines) { if (Line.bDone) { Total += Line.Points; } }

	static const TCHAR* Modes[] = { TEXT("value.exploration"), TEXT("value.survival"), TEXT("value.extreme") };
	const int32 Mode = FMath::Clamp(F.Mode, 0, 2);
	FString BestLine;
	// Best score and fastest departure for this mode, kept on this computer (Saved/MJBest.txt: per mode, score and seconds).
	{
		const FString Path = FPaths::ProjectSavedDir() / TEXT("MJBest.txt");
		int32 BestScore[3] = { 0, 0, 0 };
		float BestTime[3] = { 0.0f, 0.0f, 0.0f };
		TArray<FString> Rows;
		if (FFileHelper::LoadFileToStringArray(Rows, *Path))
		{
			for (int32 i = 0; i < FMath::Min(Rows.Num(), 3); ++i)
			{
				FString A, B;
				if (Rows[i].Split(TEXT(" "), &A, &B)) { BestScore[i] = FCString::Atoi(*A); BestTime[i] = FCString::Atof(*B); }
			}
		}
		bool bChanged = false;
		if (Total > BestScore[Mode]) { BestScore[Mode] = Total; bChanged = true; }
		if (bLeft && (BestTime[Mode] <= 0.0f || F.PlaySeconds < BestTime[Mode])) { BestTime[Mode] = F.PlaySeconds; bChanged = true; }
		if (bChanged)
		{
			Rows.Reset();
			for (int32 i = 0; i < 3; ++i) { Rows.Add(FString::Printf(TEXT("%d %.1f"), BestScore[i], BestTime[i])); }
			FFileHelper::SaveStringArrayToFile(Rows, *Path);
		}
		BestLine = MJ::TF(TEXT("report.best"), { FString::FromInt(BestScore[Mode]), BestTime[Mode] > 0.0f ? Clock(BestTime[Mode]) : FString(TEXT("—")) }).ToString();
	}
	// After a lift-off, the Earth poster from the cabin beside the sheet: the way home (brief 3.2, point 28).
	if (bLeft) { S.Body.Add(TEXT("@ R_EarthPoster")); }
	// The verdict: three steps for a departure, raised by the optional work; the storm's win otherwise.
	S.Body.Add(TEXT("# ") + MJ::S(bLeft ? (Optional >= 450 ? TEXT("report.verdict.clean") : (Optional >= 150 ? TEXT("report.verdict.got") : TEXT("report.verdict.barely"))) : TEXT("report.verdict.lost")));
	S.Body.Add(MJ::TF(TEXT("report.total"), { FString::FromInt(Total) }).ToString() + TEXT("   ·   ") + BestLine);
	if (!bLeft)
	{
		S.Body.Add(MJ::S(F.Ending == 3 ? TEXT("report.reason.air") : TEXT("report.reason.window")));
		S.Body.Add(MJ::S(TEXT("report.lost")));
	}
	S.Body.Add(MJ::S(bLeft ? TEXT("report.ship.left") : TEXT("report.ship.stayed")));
	S.Body.Add(MJ::TF(TEXT("report.mode"), { MJ::S(Modes[Mode]), Clock(F.PlaySeconds) }).ToString());
	S.Body.Add(TEXT("# ") + MJ::S(TEXT("report.h.sheet")));
	for (const FLine& Line : Lines)
	{
		S.Body.Add(Line.bDone ? FString::Printf(TEXT("+%d   %s"), Line.Points, *Line.Text) : FString::Printf(TEXT("~ —   %s"), *Line.Text));
	}

	S.Body.Add(TEXT(""));
	S.Body.Add(MJ::S(TEXT("report.next")));

	// The end of the game (brief 0.64): no choice to make. Closing the card (Continue, or Esc) plays the credits and
	// thanks film full screen, skippable like the intro (Esc, Space, a click), then the main menu. The Credits page and
	// its films stay in the main menu.
	auto Close = [this]()
	{
		if (MJMovie::IsOpen()) { return; }
		UE_LOG(LogMJ, Log, TEXT("Report: closed, the credits film, then the main menu"));
		TWeakObjectPtr<AMJGameMode> Self(Game());
		OpenMovie({ TEXT("credits_v3_1080p_web.mp4") }, MJMovie::EUse::Boot, true, [Self](bool)
		{
			if (AMJGameMode* G = Self.Get()) { G->ReturnToMenu(); }
		});
	};
	FMJItem Continue;
	Continue.Label = MJ::T(TEXT("report.close"));
	Continue.Help = MJ::T(TEXT("report.close.help"));
	Continue.OnActivate = Close;
	S.Items.Add(Continue);
	S.OnBack = Close;
	return S;
}

// ---------------------------------------------------------------------------------------------
// Settings

void AMJHUD::ChangeDisplay(TFunction<void(UMJUserSettings*)> Change)
{
	// Display mode and resolution apply at once, then ask to be kept; they revert alone after 15 s.
	UMJUserSettings* Settings = UMJUserSettings::Get();
	if (!Settings)
	{
		return;
	}
	Change(Settings);
	Settings->ApplyResolutionSettings(false);
	Push([this]() { return BuildKeepDisplay(); });
}

FMJScreen AMJHUD::BuildKeepDisplay()
{
	FMJScreen S;
	S.Id = TEXT("KeepDisplay");
	S.Title = MJ::T(TEXT("display.keep"));
	S.Subtitle = MJ::T(TEXT("display.keep.detail"));
	S.bFullShade = true;
	S.Countdown = 15.0f;
	auto Revert = [this]()
	{
		UMJUserSettings* Settings = UMJUserSettings::Get();
		if (!Settings)
		{
			Pop();
			return;
		}
		Settings->RevertVideoMode();
		Settings->ApplyResolutionSettings(false);
		Pop();
	};
	S.OnCountdown = Revert;
	S.OnBack = Revert;
	FMJItem Keep;
	Keep.Label = MJ::T(TEXT("display.keep.yes"));
	Keep.OnActivate = [this]()
	{
		UMJUserSettings* Settings = UMJUserSettings::Get();
		if (Settings)
		{
			Settings->ConfirmVideoMode();
			Settings->SaveSettings();
		}
		Pop();
	};
	FMJItem Back;
	Back.Label = MJ::T(TEXT("display.keep.no"));
	Back.OnActivate = Revert;
	S.Items.Add(Back);
	S.Items.Add(Keep);
	return S;
}

FMJScreen AMJHUD::BuildSettings()
{
	FMJScreen S;
	S.Id = TEXT("Settings");
	S.Title = MJ::T(TEXT("menu.settings"));
	S.bFullShade = Game() && Game()->App() == EMJApp::Paused;
	static const TCHAR* TabKeys[] = { TEXT("tab.language"), TEXT("tab.controls"), TEXT("tab.keys"), TEXT("tab.audio"), TEXT("tab.video"), TEXT("tab.game"), TEXT("tab.accessibility") };
	for (const TCHAR* Key : TabKeys)
	{
		S.Tabs.Add(MJ::T(Key));
	}
	S.Tab = (int32)SettingsTab;
	S.OnTab = [this](int32 Index)
	{
		SetCapture(EMJCapture::Idle);
		SettingsTab = (EMJSettingsTab)Index;
		if (FMJEntry* Entry = Top()) { Entry->Scroll = 0.0f; }
	};
	AddSettingsItems(S, SettingsTab);

	FMJItem Reset;
	Reset.Label = MJ::T(TEXT("settings.reset"));
	Reset.Help = MJ::T(TEXT("settings.reset.help"));
	Reset.OnActivate = [this]()
	{
		UMJUserSettings* Settings = UMJUserSettings::Get();
		if (!Settings) { return; }
		Settings->ResetTab(SettingsTab);
		Settings->Commit();
		Rebuild();
	};
	S.Items.Add(Reset);
	S.Items.Add(BackItem(this));
	return S;
}

void AMJHUD::AddSettingsItems(FMJScreen& S, EMJSettingsTab Tab)
{
	switch (Tab)
	{
	case EMJSettingsTab::Language:
	{
		FMJItem Language;
		Language.Label = MJ::T(TEXT("set.language"));
		Language.Help = MJ::T(TEXT("set.language.help"));
		Language.Value = []() { return MJ::T(TEXT("language.name")); };
		Language.OnAdjust = [](int32 Direction)
		{
			UMJUserSettings* St = UMJUserSettings::Get();
			const TArray<FString>& All = MJ::Languages();
			if (!St || All.Num() == 0) { return; }
			const int32 Found = All.IndexOfByKey(St->Language);
			const int32 Index = Found == INDEX_NONE ? 0 : Found;
			St->Language = All[(Index + Direction + All.Num()) % All.Num()];
			St->Commit();
		};
		S.Items.Add(Language);
		S.Items.Add(Toggle(TEXT("set.subtitles"), &UMJUserSettings::bSubtitles));
		S.Items.Add(Choice(TEXT("set.subtitlesize"), &UMJUserSettings::SubtitleSize, { 0, 1, 2 }, { TEXT("value.small"), TEXT("value.medium"), TEXT("value.large") }));
		S.Items.Add(Toggle(TEXT("set.subtitlebg"), &UMJUserSettings::bSubtitleBackground));
		break;
	}
	case EMJSettingsTab::Controls:
		S.Items.Add(Slider(TEXT("set.mouse"), &UMJUserSettings::MouseSensitivity, 0.2f, 3.0f, 0.1f, Times));
		S.Items.Add(Slider(TEXT("set.gamepad"), &UMJUserSettings::GamepadSensitivity, 0.2f, 3.0f, 0.1f, Times));
		S.Items.Add(Toggle(TEXT("set.inverty"), &UMJUserSettings::bInvertY));
		S.Items.Add(Toggle(TEXT("set.vibration"), &UMJUserSettings::bVibration));
		break;
	case EMJSettingsTab::Keys:
		for (const MJ::FAction& Action : MJ::Actions())
		{
			const FString Id = Action.Id;
			FMJItem Item;
			Item.Label = MJ::T(TEXT("action.") + Id);
			Item.Help = MJ::T(TEXT("set.keys.help"));
			auto Show = [this, Id](bool bPad)
			{
				if (CaptureState == EMJCapture::Listening && CaptureAction == Id && bCaptureGamepad == bPad)
				{
					return MJ::T(TEXT("set.keys.listening"));
				}
				TArray<FString> Names;
				for (const FKey& Key : MJ::Keys(Id, bPad))
				{
					if (Key.IsValid()) { Names.Add(MJ::KeyName(Key)); }
				}
				return FText::FromString(Names.Num() ? FString::Join(Names, TEXT(" / ")) : TEXT("—"));
			};
			Item.Value = [Show]() { return Show(false); };
			Item.Value2 = [Show]() { return Show(true); };
			Item.OnActivateColumn = [this, Id](int32 Column)
			{
				CaptureAction = Id;
				bCaptureGamepad = Column == 1;
				SetCapture(EMJCapture::Listening);
			};
			S.Items.Add(Item);
		}
		break;
	case EMJSettingsTab::Audio:
		S.Items.Add(Slider(TEXT("set.master"), &UMJUserSettings::MasterVolume, 0.0f, 1.0f, 0.05f, Percent));
		S.Items.Add(Slider(TEXT("set.music"), &UMJUserSettings::MusicVolume, 0.0f, 1.0f, 0.05f, Percent));
		S.Items.Add(Slider(TEXT("set.sfx"), &UMJUserSettings::SfxVolume, 0.0f, 1.0f, 0.05f, Percent));
		S.Items.Add(Slider(TEXT("set.ambience"), &UMJUserSettings::AmbienceVolume, 0.0f, 1.0f, 0.05f, Percent));
		S.Items.Add(Slider(TEXT("set.voice"), &UMJUserSettings::VoiceVolume, 0.0f, 1.0f, 0.05f, Percent));
		break;
	case EMJSettingsTab::Video:
	{
		FMJItem Mode;
		Mode.Label = MJ::T(TEXT("set.display"));
		Mode.Help = MJ::T(TEXT("set.display.help"));
		Mode.Value = []()
		{
			const UMJUserSettings* St = UMJUserSettings::Get();
			if (!St) { return FText::GetEmpty(); }
			const EWindowMode::Type Current = St->GetFullscreenMode();
			return MJ::T(Current == EWindowMode::Windowed ? TEXT("value.windowed") : (Current == EWindowMode::WindowedFullscreen ? TEXT("value.borderless") : TEXT("value.fullscreen")));
		};
		Mode.OnAdjust = [this](int32 Direction)
		{
			ChangeDisplay([Direction](UMJUserSettings* St)
			{
				if (!St) { return; }
				static const EWindowMode::Type Order[] = { EWindowMode::Windowed, EWindowMode::WindowedFullscreen, EWindowMode::Fullscreen };
				int32 Index = 0;
				for (int32 i = 0; i < 3; ++i) { if (Order[i] == St->GetFullscreenMode()) { Index = i; } }
				St->SetFullscreenMode(Order[(Index + Direction + 3) % 3]);
			});
		};
		S.Items.Add(Mode);

		FMJItem Resolution;
		Resolution.Label = MJ::T(TEXT("set.resolution"));
		Resolution.Help = MJ::T(TEXT("set.resolution.help"));
		Resolution.Value = []()
		{
			const UMJUserSettings* St = UMJUserSettings::Get();
			if (!St) { return FText::GetEmpty(); }
			const FIntPoint R = St->GetScreenResolution();
			return FText::FromString(FString::Printf(TEXT("%d × %d"), R.X, R.Y));
		};
		Resolution.OnAdjust = [this](int32 Direction)
		{
			TArray<FIntPoint> All;
			UKismetSystemLibrary::GetSupportedFullscreenResolutions(All);
			if (All.Num() == 0)
			{
				return;
			}
			ChangeDisplay([Direction, All](UMJUserSettings* St)
			{
				if (!St || All.Num() == 0) { return; }
				int32 Index = All.IndexOfByKey(St->GetScreenResolution());
				if (Index == INDEX_NONE) { Index = All.Num() - 1; }
				St->SetScreenResolution(All[(Index + Direction + All.Num()) % All.Num()]);
			});
		};
		S.Items.Add(Resolution);

		FMJItem VSync;
		VSync.Label = MJ::T(TEXT("set.vsync"));
		VSync.Help = MJ::T(TEXT("set.vsync.help"));
		VSync.Value = []()
		{
			const UMJUserSettings* St = UMJUserSettings::Get();
			return OnOff(St && St->IsVSyncEnabled());
		};
		VSync.OnAdjust = [](int32)
		{
			UMJUserSettings* St = UMJUserSettings::Get();
			if (!St) { return; }
			St->SetVSyncEnabled(!St->IsVSyncEnabled());
			St->Commit();
		};
		S.Items.Add(VSync);

		FMJItem Limit;
		Limit.Label = MJ::T(TEXT("set.fpslimit"));
		Limit.Help = MJ::T(TEXT("set.fpslimit.help"));
		Limit.Value = []()
		{
			const UMJUserSettings* St = UMJUserSettings::Get();
			if (!St) { return FText::GetEmpty(); }
			const int32 Current = FMath::RoundToInt(St->GetFrameRateLimit());
			return Current <= 0 ? MJ::T(TEXT("value.unlimited")) : FText::FromString(FString::Printf(TEXT("%d"), Current));
		};
		Limit.OnAdjust = [](int32 Direction)
		{
			static const int32 Steps[] = { 0, 30, 60, 90, 120, 144 };
			UMJUserSettings* St = UMJUserSettings::Get();
			if (!St) { return; }
			int32 Index = 0;
			for (int32 i = 0; i < 6; ++i) { if (Steps[i] == FMath::RoundToInt(St->GetFrameRateLimit())) { Index = i; } }
			St->SetFrameRateLimit(Steps[(Index + Direction + 6) % 6]);
			St->Commit();
		};
		S.Items.Add(Limit);

		FMJItem Quality;
		Quality.Label = MJ::T(TEXT("set.quality"));
		Quality.Help = MJ::T(TEXT("set.quality.help"));
		Quality.Value = []()
		{
			static const TCHAR* Names[] = { TEXT("value.low"), TEXT("value.mediumq"), TEXT("value.high"), TEXT("value.epic") };
			const UMJUserSettings* St = UMJUserSettings::Get();
			if (!St) { return FText::GetEmpty(); }
			const int32 Level = St->GetOverallScalabilityLevel();
			return Level < 0 ? MJ::T(TEXT("value.custom")) : MJ::T(Names[FMath::Clamp(Level, 0, 3)]);
		};
		Quality.OnAdjust = [](int32 Direction)
		{
			UMJUserSettings* St = UMJUserSettings::Get();
			if (!St) { return; }
			const int32 Level = FMath::Clamp(St->GetOverallScalabilityLevel(), 0, 3);
			St->SetOverallScalabilityLevel((Level + Direction + 4) % 4);
			St->Commit();
		};
		S.Items.Add(Quality);

		S.Items.Add(Choice(TEXT("set.renderscale"), &UMJUserSettings::RenderScale, { 0, 50, 60, 70, 80, 90, 100 },
			{ TEXT("value.auto"), TEXT("value.p50"), TEXT("value.p60"), TEXT("value.p70"), TEXT("value.p80"), TEXT("value.p90"), TEXT("value.p100") }));
		// DLSS and FSR are third-party plugins: they would be listed here only if installed.
		S.Items.Add(Choice(TEXT("set.aa"), &UMJUserSettings::AntiAliasing, { 4, 2, 1 }, { TEXT("value.tsr"), TEXT("value.taa"), TEXT("value.fxaa") }));
		S.Items.Add(Slider(TEXT("set.gamma"), &UMJUserSettings::Gamma, 1.6f, 2.8f, 0.1f, [](float V) { return FString::Printf(TEXT("%.1f"), V); }));
		S.Items.Add(Slider(TEXT("set.fov"), &UMJUserSettings::FieldOfView, 70.0f, 110.0f, 5.0f, [](float V) { return FString::Printf(TEXT("%d°"), FMath::RoundToInt(V)); }));
		break;
	}
	case EMJSettingsTab::Game:
		S.Items.Add(Choice(TEXT("set.difficulty"), &UMJUserSettings::Difficulty, { 0, 1, 2 }, { TEXT("value.exploration"), TEXT("value.survival"), TEXT("value.extreme") }));
		S.Items.Add(Toggle(TEXT("set.markers"), &UMJUserSettings::bMarkers));
		S.Items.Add(Toggle(TEXT("set.camerashake"), &UMJUserSettings::bCameraShake));
		// No aim assist (nothing to aim at) and no camera distance (first person only): both are left out.
		break;
	case EMJSettingsTab::Accessibility:
		S.Items.Add(Choice(TEXT("set.colorvision"), &UMJUserSettings::ColorVision, { 0, 1, 2, 3 }, { TEXT("value.off"), TEXT("value.deuteranopia"), TEXT("value.protanopia"), TEXT("value.tritanopia") }));
		S.Items.Add(Choice(TEXT("set.textsize"), &UMJUserSettings::TextSize, { 0, 1, 2 }, { TEXT("value.small"), TEXT("value.medium"), TEXT("value.large") }));
		S.Items.Add(Toggle(TEXT("set.holdtoggle"), &UMJUserSettings::bHoldToggle));
		S.Items.Add(Toggle(TEXT("set.reducemotion"), &UMJUserSettings::bReduceMotion));
		break;
	default:
		break;
	}
}
