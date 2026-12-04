// The Comp window: Garf and the devices of Elias's network on the left, the chosen device's own interface on the right.
// A device is shown, never chatted with: a diagnostic for the suit and the truck, priorities for a robot.
#include "MJUi.h"
#include "MJCore.h"
#include "MJAgency.h"
#include "MJGameMode.h"
#include "MJPlayer.h"
#include "MJWorld.h"
#include "MJSuitDoll.h"
#include "Components/SpotLightComponent.h"
#include "Framework/Application/SlateApplication.h"

void MJPaintFace(const FMJPainter& P, FName Who, FVector2D Pos, float Size, double Now, bool bMotion, bool bSpeaking);
void MJPaintChannel(const FMJPainter& P, FName Who, FVector2D Pos, double Now, bool bMotion);

namespace
{
	FString Whole(float Value) { return FString::FromInt(MJStyle::Whole(Value)); }

	/** A ring gauge with its figure in the middle and a word under it. */
	void Gauge(const FMJPainter& P, FVector2D Centre, float Radius, float Percent, const FLinearColor& Colour, const FString& Under, float Thickness = 9.0f)
	{
		P.Arc(Centre, Radius, 0.0f, 360.0f, FLinearColor(1, 1, 1, 0.1f), Thickness);
		FMJPainter Q = P;
		++Q.Layer;
		Q.Arc(Centre, Radius, 0.0f, 360.0f * FMath::Clamp(Percent / 100.0f, 0.0f, 1.0f), Colour, Thickness);
		const FString Figure = Whole(Percent);
		const FVector2D Extent = P.Measure(Figure, 2, Radius * 0.62f);
		Q.Text(Centre - FVector2D(Extent.X * 0.5f + Radius * 0.1f, Radius * 0.42f), Figure, 2, Radius * 0.62f, MJStyle::Ink);
		Q.Text(Centre + FVector2D(Extent.X * 0.5f - Radius * 0.06f, -Radius * 0.12f), TEXT("%"), 1, Radius * 0.28f, MJStyle::Dim);
		if (!Under.IsEmpty()) { Q.TextCentred(Centre + FVector2D(0.0f, Radius * 0.28f), Under, 1, FMath::Max(13.0f, Radius * 0.2f), Colour); }
	}

	/** A labelled bar with its figure on the right. */
	float Meter(const FMJPainter& P, FVector2D Pos, float Width, const FString& Label, float Value, float Room, const FLinearColor& Colour, const FString& Unit = FString())
	{
		P.Text(Pos, Label, 1, 16.5f, MJStyle::Ink);
		const FString Figure = MJStyle::TankText(Value, Room) + Unit;
		P.Text(FVector2D(Pos.X + Width - P.Measure(Figure, 2, 16.5f).X, Pos.Y), Figure, 2, 16.5f, Colour);
		P.Box(Pos + FVector2D(0.0f, 28.0f), FVector2D(Width, 8.0f), FLinearColor(1, 1, 1, 0.1f));
		P.Box(Pos + FVector2D(0.0f, 28.0f), FVector2D(Width * FMath::Clamp(Value / FMath::Max(Room, 0.01f), 0.0f, 1.0f), 8.0f), Colour);
		return 54.0f;
	}

	/** The suit as a diagnostic figure: front view in lines, each module with its own state. */
	void SuitFigure(const FMJPainter& P, FVector2D Top, float H, const FLinearColor& Colour)
	{
		auto Pt = [&](float X, float Y) { return Top + FVector2D(X, Y) * H; };
		const float T = 2.5f;
		P.Ring(Pt(0.0f, 0.085f), 0.075f * H, Colour, T);                                                       // helmet
		P.Arc(Pt(0.0f, 0.085f), 0.05f * H, -70.0f, 70.0f, FLinearColor(Colour.R, Colour.G, Colour.B, 0.5f), T); // visor
		P.Lines({ Pt(-0.1f, 0.17f), Pt(0.1f, 0.17f), Pt(0.135f, 0.21f), Pt(0.105f, 0.5f), Pt(-0.105f, 0.5f), Pt(-0.135f, 0.21f), Pt(-0.1f, 0.17f) }, Colour, T); // torso
		P.Lines({ Pt(-0.06f, 0.24f), Pt(0.06f, 0.24f), Pt(0.06f, 0.34f), Pt(-0.06f, 0.34f), Pt(-0.06f, 0.24f) }, FLinearColor(Colour.R, Colour.G, Colour.B, 0.55f), 2.0f); // chest unit
		for (const float S : { -1.0f, 1.0f })
		{
			P.Lines({ Pt(S * 0.135f, 0.21f), Pt(S * 0.2f, 0.36f), Pt(S * 0.215f, 0.5f), Pt(S * 0.18f, 0.51f), Pt(S * 0.16f, 0.37f), Pt(S * 0.115f, 0.27f) }, Colour, T); // arm
			P.Ring(Pt(S * 0.2f, 0.54f), 0.028f * H, Colour, T);                                                                                         // glove
			P.Lines({ Pt(S * 0.02f, 0.5f), Pt(S * 0.03f, 0.88f), Pt(S * 0.1f, 0.88f), Pt(S * 0.105f, 0.5f) }, Colour, T);                                // leg
			P.Lines({ Pt(S * 0.022f, 0.88f), Pt(S * 0.02f, 0.96f), Pt(S * 0.135f, 0.96f), Pt(S * 0.125f, 0.9f), Pt(S * 0.1f, 0.88f) }, Colour, T);       // boot
			P.Lines({ Pt(S * 0.03f, 0.67f), Pt(S * 0.1f, 0.67f) }, FLinearColor(Colour.R, Colour.G, Colour.B, 0.5f), 2.0f);                              // knee
		}
	}
}

void AMJHUD::PaintComp(FMJPainter& P) const
{
	Hits.Reset();
	BarRobot = -1;
	BarMin = BarMax = FVector2D::ZeroVector;
	const AMJGameMode* GameMode = Game();
	const AMJPlayerController* PC = Player();
	const UMJUserSettings* Settings = UMJUserSettings::Get();
	if (!GameMode || !PC || !Settings || !GameMode->Mission || PC->CompState() != EMJCompState::Open)
	{
		return;
	}
	const FMJFacts& F = GameMode->Mission->Facts;
	const double Now = FSlateApplication::Get().GetCurrentTime();
	const bool bMotion = Settings->MotionAllowed();
	const float TS = P.TextScale;
	const TArray<FMJDevice> Devices = GameMode->Devices();
	const int32 Selected = FMath::Clamp(PC->CompDevice, 0, Devices.Num() - 1);
	const FMJDevice& Device = Devices[Selected];
	const EMJCompFocus Focus = PC->CompFocus();
	if (Device.Kind != EMJDevice::Robot || Device.bGrey) { MenuRow = -1; } // a drop-down belongs to the robot sheet only

	// The window.
	const float Margin = FMath::Clamp((P.Size.X - 1560.0f) * 0.5f, 60.0f, 400.0f);
	const FVector2D Win(Margin, 78.0f);
	const FVector2D WinSize(P.Size.X - 2.0f * Margin, 924.0f);
	const float ListWidth = 336.0f;
	P.Box(FVector2D::ZeroVector, P.Size, FLinearColor(0.0f, 0.0f, 0.0f, 0.45f));
	++P.Layer;
	P.RBox(Win, WinSize, 16.0f, FLinearColor(0.011f, 0.01f, 0.01f, 0.975f));
	++P.Layer;
	P.RBox(Win, FVector2D(ListWidth, WinSize.Y), 16.0f, FLinearColor(0.024f, 0.022f, 0.021f, 1.0f));
	P.Box(Win + FVector2D(ListWidth, 16.0f), FVector2D(1.0f, WinSize.Y - 32.0f), FLinearColor(1, 1, 1, 0.07f));
	++P.Layer;

	// ---- Left: Garf, then the network ----
	FMJLine Line;
	float LineRatio = 0.0f;
	const bool bSpeaking = GameMode->CurrentLine(Line, LineRatio);
	const bool bOther = bSpeaking && Line.Who != TEXT("garf") && Line.Who != TEXT("elias") && LineRatio >= 0.0f;
	const FVector2D Head = Win + FVector2D(ListWidth * 0.5f, 40.0f);
	{
		// Garf's mark writes itself when the window opens. When Odette (or a voice on the radio) comes in, her face takes its place.
		FMJPainter Q = P;
		if (bOther)
		{
			MJPaintFace(Q, Line.Who, Head - FVector2D(52.0f, 0.0f), 104.0f, Now, bMotion, true);
			P.TextCentred(Head + FVector2D(0.0f, 112.0f), MJ::S(TEXT("who.") + Line.Who.ToString()), 2, 26.0f, MJStyle::Ink);
		}
		else
		{
			const bool bGarf = bSpeaking && Line.Who == TEXT("garf");
			Q.Garf(Head + FVector2D(0.0f, 52.0f), 104.0f, 1.0f, (bGarf && bMotion) ? 0.5f + 0.5f * FMath::Sin(Now * 9.0) : (bMotion ? 0.25f + 0.25f * FMath::Sin(Now * 1.6) : 0.0f));
			P.TextCentred(Head + FVector2D(0.0f, 112.0f), MJ::S(TEXT("device.garf")), 2, 26.0f, MJStyle::Ink);
		}
	}
	float Y = Win.Y + 196.0f;
	const float RowHeight = 84.0f;
	for (int32 i = 0; i < Devices.Num(); ++i)
	{
		const FMJDevice& Each = Devices[i];
		const bool bThis = i == Selected;
		const FVector2D Row(Win.X + 14.0f, Y);
		const FVector2D RowSize(ListWidth - 28.0f, RowHeight - 8.0f);
		if (bThis)
		{
			P.RBox(Row, RowSize, 10.0f, FLinearColor(1, 1, 1, Focus == EMJCompFocus::List ? 0.1f : 0.055f));
			if (Focus == EMJCompFocus::List) { P.Box(Row + FVector2D(0.0f, 14.0f), FVector2D(3.0f, RowSize.Y - 28.0f), MJStyle::Accent); }
		}
		Hits.Add({ 0, i, Row, Row + RowSize });
		FMJPainter Q = P;
		++Q.Layer;
		const FVector2D Disc = Row + FVector2D(44.0f, RowSize.Y * 0.5f);
		const FLinearColor Ink = Each.bGrey ? FLinearColor(0.42f, 0.41f, 0.4f) : MJStyle::Ink;
		const FLinearColor Edge = Each.bGrey ? FLinearColor(0.3f, 0.3f, 0.3f) : (Each.Kind == EMJDevice::Suit ? MJStyle::BatteryColour(F.Suit) : (Each.Kind == EMJDevice::Truck ? MJStyle::BatteryColour(F.TruckCharge) : (Each.Kind == EMJDevice::Robot ? MJStyle::BatteryColour(F.Robots[Each.Index].Battery) : MJStyle::Good)));
		if (Each.Kind == EMJDevice::Garf)
		{
			Q.Garf(Disc, 50.0f, 1.0f, 0.0f);
		}
		else
		{
			Q.RBox(Disc - FVector2D(28.0f, 28.0f), FVector2D(56.0f, 56.0f), 28.0f, FLinearColor(0.02f, 0.02f, 0.02f, 1.0f));
			++Q.Layer;
			if (Each.Kind == EMJDevice::Suit) { SuitFigure(Q, Disc - FVector2D(0.0f, 23.0f), 46.0f, Ink); }
			else { Q.Image(Disc - FVector2D(25.0f, 25.0f), FVector2D(50.0f, 50.0f), MJStyle::Image(Each.Icon), Each.bGrey ? FLinearColor(0.35f, 0.35f, 0.35f, 0.8f) : FLinearColor::White); }
			++Q.Layer;
			Q.Ring(Disc, 28.0f, Edge, 2.0f);
		}
		Q.Text(Row + FVector2D(88.0f, 12.0f), Each.Name.ToString(), bThis ? 2 : 1, 21.0f, Ink);
		Q.Text(Row + FVector2D(88.0f, 42.0f), Each.Status.ToString(), 0, 15.5f, Each.bGrey ? FLinearColor(0.4f, 0.39f, 0.38f) : MJStyle::Dim);
		Y += RowHeight;
	}

	// ---- Right: the device's own interface ----
	const FVector2D Pane(Win.X + ListWidth + 44.0f, Win.Y + 34.0f);
	const float PaneWidth = WinSize.X - ListWidth - 88.0f;
	const float PaneBottom = Win.Y + WinSize.Y - 66.0f;
	P.Text(Pane, Device.Name.ToString(), 2, 40.0f, MJStyle::Ink);
	{
		// No countdown here either (brief 0.64): the storm is what the player feels, not a clock.
		const FString Header = GameMode->WhoWhereWhen().ToString() + TEXT("  ·  ") + GameMode->ClockText();
		P.Text(FVector2D(Pane.X + PaneWidth - P.Measure(Header, 1, 15.0f).X, Pane.Y + 22.0f), Header, 1, 15.0f, MJStyle::Dim);
	}
	P.Box(Pane + FVector2D(0.0f, 66.0f), FVector2D(PaneWidth, 1.0f), FLinearColor(1, 1, 1, 0.1f));
	const FVector2D Body = Pane + FVector2D(0.0f, 92.0f);
	++P.Layer;


	switch (Device.Kind)
	{
	case EMJDevice::Garf:
	{
		// Brief 3.3, section 25: the Comp shows the missions, not a conversation. The main mission (the one that ends the
		// game: lift off) on top, set apart; the side missions under it, each with a pin that puts it on the visor or takes
		// it off. What can be asked of Garf stays, on the right. What is said stays in the subtitles, when it is said.
		const TArray<FMJSideMission> Sides = GameMode->SideMissions();
		const float AskWidth = FMath::Min(360.0f, PaneWidth * 0.32f);
		const float MainWidth = PaneWidth;
		float Top = Body.Y - 6.0f;

		// -- The main mission: a card with an accent edge.
		{
			TArray<FMJObjectiveLine> Lines;
			GameMode->ObjectiveLines(Lines);
			FVector Target;
			FText TargetName;
			const bool bGuide = GameMode->Guidance(Target, TargetName);
			const FString Detail = GameMode->ObjectiveDetail().ToString();
			const TArray<FString> DetailLines = Detail.IsEmpty() ? TArray<FString>() : P.Wrap(Detail, MainWidth - 80.0f, 0, 17.0f);
			int32 Following = 0;
			for (const FMJObjectiveLine& Each : Lines) { if (Each.Kind == FMJObjectiveLine::EKind::Next) { ++Following; } }
			const float CardHeight = (96.0f + 34.0f + DetailLines.Num() * 23.0f + (bGuide ? 32.0f : 0.0f) + (Following > 0 ? 30.0f : 0.0f)) * TS + 18.0f;
			P.RBox(FVector2D(Body.X, Top), FVector2D(MainWidth, CardHeight), 12.0f, FLinearColor(0.93f, 0.42f, 0.16f, 0.07f));
			FMJPainter Q = P;
			++Q.Layer;
			Q.Box(FVector2D(Body.X, Top + 14.0f), FVector2D(4.0f, CardHeight - 28.0f), MJStyle::Accent);
			const float X = Body.X + 30.0f;
			float CY = Top + 18.0f;
			Q.Text(FVector2D(X, CY), MJ::S(TEXT("comp.missions.main")), 3, 14.0f, MJStyle::Accent);
			CY += 24.0f * TS;
			Q.Text(FVector2D(X, CY), MJ::S(TEXT("mission.main")), 2, 32.0f, MJStyle::Ink);
			CY += 54.0f * TS;
			// The step now, with its figures, and where Garf points.
			const FVector2D Tip(X + 8.0f, CY + 13.0f);
			Q.Lines({ Tip + FVector2D(-7.0f, -7.0f), Tip, Tip + FVector2D(-7.0f, 7.0f) }, MJStyle::Accent, 2.5f);
			Q.Text(FVector2D(X + 24.0f, CY), GameMode->ObjectiveTitle().ToString(), 1, 21.0f, MJStyle::Ink);
			CY += 34.0f * TS;
			for (const FString& Part : DetailLines)
			{
				Q.Text(FVector2D(X + 24.0f, CY), Part, 0, 17.0f, MJStyle::Dim);
				CY += 23.0f * TS;
			}
			if (bGuide)
			{
				FVector Eye;
				FRotator View;
				PC->GetPlayerViewPoint(Eye, View);
				const int32 Metres = FMath::RoundToInt(FVector::Dist(Eye, Target) / 100.0f);
				Q.Text(FVector2D(X + 24.0f, CY + 4.0f), FString::Printf(TEXT("→  %s  ·  %d m"), *TargetName.ToString(), Metres), 1, 17.0f, MJStyle::Accent);
				CY += 32.0f * TS;
			}
			if (Following > 0)
			{
				FString Then;
				for (const FMJObjectiveLine& Each : Lines)
				{
					if (Each.Kind == FMJObjectiveLine::EKind::Next) { Then += (Then.IsEmpty() ? TEXT("") : TEXT("   ·   ")) + Each.Text; }
				}
				Q.Text(FVector2D(X + 24.0f, CY + 2.0f), MJ::S(TEXT("comp.missions.then")) + TEXT("   ") + Then, 0, 15.5f, FLinearColor(1, 1, 1, 0.45f));
			}
			Top += CardHeight + 30.0f;
		}

		// -- The side missions, each with its pin.
		const float SideWidth = PaneWidth - AskWidth - 50.0f;
		P.Text(FVector2D(Body.X, Top), MJ::S(TEXT("comp.missions.side")), 3, 14.0f, MJStyle::Dim);
		P.Text(FVector2D(Body.X + SideWidth - P.Measure(MJ::S(TEXT("comp.missions.pinhelp")), 0, 14.0f).X, Top), MJ::S(TEXT("comp.missions.pinhelp")), 0, 14.0f, FLinearColor(1, 1, 1, 0.4f));
		const float ListTop = Top + 30.0f * TS;
		const float SideRow = 58.0f;
		for (int32 i = 0; i < Sides.Num(); ++i)
		{
			const FMJSideMission& Side = Sides[i];
			const FVector2D Row(Body.X, ListTop + i * (SideRow + 8.0f));
			const bool bThis = Focus != EMJCompFocus::List && PC->CompRow == i;
			P.RBox(Row, FVector2D(SideWidth, SideRow), 10.0f, FLinearColor(1, 1, 1, bThis ? 0.1f : 0.04f));
			FMJPainter Q = P;
			++Q.Layer;
			if (bThis) { Q.Box(Row + FVector2D(0.0f, 12.0f), FVector2D(3.0f, SideRow - 24.0f), MJStyle::Accent); }
			// The pin: a round head on a short needle, leaning. Filled in the accent when pinned, an outline when not.
			const FVector2D PinHead = Row + FVector2D(32.0f, SideRow * 0.5f - 5.0f);
			const FLinearColor PinColour = Side.bPinned ? MJStyle::Accent : FLinearColor(1, 1, 1, 0.35f);
			Q.Lines({ PinHead + FVector2D(-2.0f, 6.0f), PinHead + FVector2D(-9.0f, 17.0f) }, PinColour, 2.5f);
			if (Side.bPinned) { Q.RBox(PinHead - FVector2D(8.0f, 8.0f), FVector2D(16.0f, 16.0f), 8.0f, PinColour); }
			else { Q.Ring(PinHead, 8.0f, PinColour, 2.0f); }
			const FLinearColor Ink = Side.Done() ? FLinearColor(1, 1, 1, 0.5f) : (Side.bPinned ? MJStyle::Ink : FLinearColor(1, 1, 1, 0.62f));
			const FString Count = MJStyle::TankText((float)Side.Have, (float)Side.Of);
			const FString MissingNames = (Side.Id == 3 && !Side.Done()) ? GameMode->MissingGearList() : FString();
			const float NameLimit = SideWidth - 66.0f - Q.Measure(Count, 3, 18.0f).X - 28.0f;
			const bool bGearNames = !MissingNames.IsEmpty() && Q.Measure(MissingNames, 0, 13.0f).X <= NameLimit;
			Q.Text(Row + FVector2D(66.0f, bGearNames ? 8.0f : SideRow * 0.5f - 13.0f), Side.Title, Side.bPinned ? 2 : 1, 19.0f, Ink);
			Q.Text(Row + FVector2D(SideWidth - 22.0f - P.Measure(Count, 3, 18.0f).X, SideRow * 0.5f - 12.0f), Count, 3, 18.0f, Side.Done() ? MJStyle::Good : Ink);
			if (bGearNames)
			{
				Q.Text(Row + FVector2D(66.0f, 32.0f), MissingNames, 0, 13.0f, MJStyle::Dim);
			}
			Hits.Add({ 5, i, Row, Row + FVector2D(SideWidth, SideRow) });
		}

		// -- What can be asked of Garf, on the right.
		const FVector2D Ask(Body.X + SideWidth + 50.0f, Top);
		P.Text(Ask, MJ::S(TEXT("comp.panel.ask")), 3, 14.0f, MJStyle::Dim);
		const float AskRow = 36.0f * TS;
		for (int32 t = 0; t < GameMode->CompTopicCount(); ++t)
		{
			const int32 RowIndex = Sides.Num() + t;
			const FVector2D Row = Ask + FVector2D(0.0f, 30.0f * TS + t * AskRow);
			const bool bThis = Focus != EMJCompFocus::List && PC->CompRow == RowIndex;
			if (bThis) { P.Box(Row + FVector2D(-12.0f, 5.0f), FVector2D(3.0f, AskRow - 12.0f), MJStyle::Accent); }
			P.Text(Row + FVector2D(bThis ? 6.0f : 0.0f, 4.0f), GameMode->CompTopicLabel(t).ToString(), bThis ? 2 : 0, 18.0f, bThis ? MJStyle::Ink : MJStyle::Dim);
			Hits.Add({ 1, RowIndex, Row, Row + FVector2D(AskWidth, AskRow) });
		}
		break;
	}

	case EMJDevice::Suit:
	{
		// Brief 3.35, DOLL: the player's real suit as a live 3D doll (MJSuitDoll.cpp), and the equipment he really carries, each
		// piece tied to the doll by a dot and a line to its card: icon, state, key. Only what exists in the game's code.
		const bool bPad = MJ::UsingGamepad();
		const AMJCharacter* EliasPawn = Cast<AMJCharacter>(PC->GetPawn());
		const float DollH = FMath::Min(560.0f, PaneBottom - Body.Y - 40.0f);
		const float DollW = DollH * MJDoll::Aspect();
		const FVector2D DollPos(Body.X + PaneWidth * 0.2f - DollW * 0.5f, Body.Y + 6.0f); // where the wire figure stood
		DollMin = DollPos;
		DollMax = DollPos + FVector2D(DollW, DollH);
		const FSlateBrush* DollBrush = MJDoll::Brush();
		if (DollBrush)
		{
			P.Image(DollPos, FVector2D(DollW, DollH), DollBrush);
			const FString Hint = MJ::S(TEXT("suit.page.drag"));
			P.TextCentred(DollPos + FVector2D(DollW * 0.5f, DollH + 10.0f), Hint, 0, 14.0f, MJStyle::Dim);
		}

		struct FGear { MJDoll::EGear Id; FString Name; FString State; FLinearColor StateColour; float Percent; FString Note; };
		const float Mask = PC->MaskDown();
		const bool bChestLight = EliasPawn && EliasPawn->SuitLight && EliasPawn->SuitLight->IsVisible();
		TArray<FGear> Gears;
		{
			FGear Lamp{ MJDoll::Lamp, MJ::S(TEXT("suit.page.lamp")), FString(), MJStyle::Ink, -1.0f, FString() };
			Lamp.State = !F.bLamp ? MJ::S(TEXT("suit.page.lamp.missing")) : (F.bLampOn ? MJ::S(TEXT("suit.page.on")) : MJ::S(TEXT("suit.page.off")));
			Lamp.StateColour = !F.bLamp ? MJStyle::Dim : (F.bLampOn ? MJStyle::Good : MJStyle::Ink);
			Lamp.Note = bPad ? FString() : MJ::S(TEXT("suit.page.hold"));
			Gears.Add(Lamp);
			FGear Visor{ MJDoll::Visor, MJ::S(TEXT("suit.page.visor")), FString(), MJStyle::Ink, -1.0f, FString() };
			Visor.State = Mask >= 0.99f ? MJ::S(TEXT("suit.page.visor.sealed")) : (Mask <= 0.01f ? MJ::S(TEXT("suit.page.visor.raised")) : MJ::S(TEXT("suit.page.visor.moving")));
			Visor.StateColour = Mask >= 0.99f ? MJStyle::Good : MJStyle::Ink;
			Gears.Add(Visor);
			FGear Chest{ MJDoll::ChestLight, MJ::S(TEXT("suit.page.chest")), FString(), MJStyle::Ink, -1.0f, FString() };
			Chest.State = bChestLight ? MJ::S(TEXT("suit.page.on")) : MJ::S(TEXT("suit.page.off"));
			Chest.StateColour = bChestLight ? MJStyle::Good : MJStyle::Dim;
			Gears.Add(Chest);
			FGear Tank{ MJDoll::Tank, MJ::S(TEXT("suit.page.tank")), MJ::TF(TEXT("suit.page.air"), { Whole(F.Suit) }).ToString(), MJStyle::BatteryColour(F.Suit), F.Suit, MJ::S(TEXT("suit.page.swap")) };
			Gears.Add(Tank);
		}

		const float CardX = Body.X + PaneWidth * 0.5f;
		const float CardW = PaneWidth - PaneWidth * 0.5f;
		const float CardH = 104.0f;
		const float CardGap = 14.0f;
		for (int32 g = 0; g < Gears.Num(); ++g)
		{
			const FGear& Gear = Gears[g];
			const float Top = Body.Y + 8.0f + g * (CardH + CardGap);
			const FVector2D Card(CardX, Top);

			// The line from the piece on the doll to its card (dim, and the dot hollow, when the piece is on the side the camera does not see).
			FVector2D UV;
			bool bFacing = true;
			if (DollBrush && MJDoll::Anchor(Gear.Id, UV, bFacing))
			{
				const FVector2D Dot = DollPos + FVector2D(UV.X * DollW, UV.Y * DollH);
				const FLinearColor Wire = FLinearColor(MJStyle::Accent.R, MJStyle::Accent.G, MJStyle::Accent.B, bFacing ? 0.85f : 0.35f);
				P.Lines({ Dot, FVector2D(Card.X - 6.0f, Top + CardH * 0.5f) }, Wire, 1.5f);
				if (bFacing) { P.Box(Dot - FVector2D(3.5f, 3.5f), FVector2D(7.0f, 7.0f), Wire); }
				P.Ring(Dot, 7.0f, Wire, 1.5f);
			}

			FMJPainter Q = P;
			++Q.Layer;
			Q.RBox(Card, FVector2D(CardW, CardH), 10.0f, FLinearColor(1, 1, 1, 0.045f));
			Q.Box(Card + FVector2D(0.0f, 14.0f), FVector2D(3.0f, CardH - 28.0f), Gear.StateColour);
			++Q.Layer;

			// The icon, drawn in lines.
			const FVector2D Ic = Card + FVector2D(48.0f, CardH * 0.5f);
			const FLinearColor Ink = MJStyle::Ink;
			switch (Gear.Id)
			{
			case MJDoll::Lamp:
				Q.Ring(Ic + FVector2D(-6.0f, 0.0f), 11.0f, Ink, 2.5f);
				Q.Lines({ Ic + FVector2D(5.0f, -3.0f), Ic + FVector2D(11.0f, -3.0f) }, Ink, 2.5f);
				Q.Lines({ Ic + FVector2D(5.0f, 3.0f), Ic + FVector2D(11.0f, 3.0f) }, Ink, 2.5f);
				Q.Lines({ Ic + FVector2D(13.0f, -13.0f), Ic + FVector2D(21.0f, -17.0f) }, Ink, 2.0f);
				Q.Lines({ Ic + FVector2D(15.0f, 0.0f), Ic + FVector2D(25.0f, 0.0f) }, Ink, 2.0f);
				Q.Lines({ Ic + FVector2D(13.0f, 13.0f), Ic + FVector2D(21.0f, 17.0f) }, Ink, 2.0f);
				break;
			case MJDoll::Visor:
				Q.Arc(Ic + FVector2D(0.0f, 4.0f), 17.0f, -90.0f, 90.0f, Ink, 2.5f);
				Q.Arc(Ic + FVector2D(0.0f, 4.0f), 17.0f, 90.0f, 270.0f, FLinearColor(1, 1, 1, 0.45f), 2.0f);
				Q.Lines({ Ic + FVector2D(-17.0f, 4.0f), Ic + FVector2D(17.0f, 4.0f) }, Ink, 2.0f);
				break;
			case MJDoll::ChestLight:
				Q.Lines({ Ic + FVector2D(-14.0f, -14.0f), Ic + FVector2D(14.0f, -14.0f), Ic + FVector2D(14.0f, -2.0f), Ic + FVector2D(-14.0f, -2.0f), Ic + FVector2D(-14.0f, -14.0f) }, Ink, 2.5f);
				Q.Lines({ Ic + FVector2D(-8.0f, 6.0f), Ic + FVector2D(-12.0f, 16.0f) }, Ink, 2.0f);
				Q.Lines({ Ic + FVector2D(0.0f, 6.0f), Ic + FVector2D(0.0f, 18.0f) }, Ink, 2.0f);
				Q.Lines({ Ic + FVector2D(8.0f, 6.0f), Ic + FVector2D(12.0f, 16.0f) }, Ink, 2.0f);
				break;
			case MJDoll::Tank:
				Q.Lines({ Ic + FVector2D(-9.0f, -14.0f), Ic + FVector2D(9.0f, -14.0f), Ic + FVector2D(9.0f, 20.0f), Ic + FVector2D(-9.0f, 20.0f), Ic + FVector2D(-9.0f, -14.0f) }, Ink, 2.5f);
				Q.Lines({ Ic + FVector2D(-4.0f, -14.0f), Ic + FVector2D(-4.0f, -20.0f), Ic + FVector2D(4.0f, -20.0f), Ic + FVector2D(4.0f, -14.0f) }, Ink, 2.0f);
				break;
			default: break;
			}

			Q.Text(Card + FVector2D(96.0f, 14.0f), Gear.Name, 2, 22.0f, MJStyle::Ink);
			Q.Text(Card + FVector2D(96.0f, 46.0f), Gear.State, Gear.Percent >= 0.0f ? 2 : 1, 20.0f, Gear.StateColour);
			if (Gear.Percent >= 0.0f)
			{
				const float BarW = CardW - 96.0f - 24.0f;
				Q.Box(Card + FVector2D(96.0f, 82.0f), FVector2D(BarW, 7.0f), FLinearColor(1, 1, 1, 0.1f));
				Q.Box(Card + FVector2D(96.0f, 82.0f), FVector2D(BarW * FMath::Clamp(Gear.Percent / 100.0f, 0.0f, 1.0f), 7.0f), Gear.StateColour);
			}

			// The key. Clicking it arms the change: the next key pressed becomes the key (the same setting as the Keys screen).
			const FString Action = MJDoll::KeyAction(Gear.Id, bPad);
			if (Action.IsEmpty())
			{
				const FString Auto = MJ::S(TEXT("suit.page.auto"));
				Q.Text(Card + FVector2D(CardW - 16.0f - Q.Measure(Auto, 0, 15.0f).X, 22.0f), Auto, 0, 15.0f, MJStyle::Dim);
				continue;
			}
			const bool bListening = SuitKeyRow == (int32)Gear.Id && !bPad;
			FString KeyText = TEXT("—");
			for (const FKey& Key : MJ::Keys(Action, bPad))
			{
				if (Key.IsValid()) { KeyText = MJ::KeyName(Key); break; }
			}
			if (bListening) { KeyText = MJ::S(TEXT("suit.page.listen")); }
			const float ChipW = Q.Measure(KeyText, 3, 17.0f).X + 26.0f;
			const FVector2D Chip(Card.X + CardW - ChipW - 16.0f, Top + 14.0f);
			Q.RBox(Chip, FVector2D(ChipW, 32.0f), 6.0f, bListening ? FLinearColor(MJStyle::Accent.R, MJStyle::Accent.G, MJStyle::Accent.B, 0.35f) : FLinearColor(1, 1, 1, 0.1f));
			Q.Text(Chip + FVector2D(13.0f, 5.0f), KeyText, 3, 17.0f, MJStyle::Ink);
			if (!Gear.Note.IsEmpty())
			{
				Q.Text(Card + FVector2D(CardW - 16.0f - Q.Measure(Gear.Note, 0, 14.5f).X, 54.0f), Gear.Note, 0, 14.5f, MJStyle::Dim);
			}
			if (!bPad) { Hits.Add({ 6, (int32)Gear.Id, Chip, Chip + FVector2D(ChipW, 32.0f) }); }
		}
		break;
	}

	case EMJDevice::Robot:
	{
		const FMJRobotFact& Fact = F.Robots[Device.Index];
		const float Picture = FMath::Min(430.0f, PaneWidth * 0.4f);
		P.Image(Body + FVector2D(-10.0f, 10.0f), FVector2D(Picture, Picture), MJStyle::Image(TEXT("I_SM_Robot")), Device.bGrey ? FLinearColor(0.3f, 0.3f, 0.3f, 0.7f) : FLinearColor::White);
		if (Device.bGrey)
		{
			// Not on the network: say why, and what brings it back.
			P.Text(Body + FVector2D(Picture + 30.0f, 30.0f), Device.Status.ToString(), 2, 26.0f, MJStyle::Dim);
			P.Wrapped(Body + FVector2D(Picture + 30.0f, 78.0f), PaneWidth - Picture - 40.0f, MJ::S(Fact.Link == 0 ? TEXT("robot.grey.offline") : TEXT("robot.grey.nosignal")), 0, 18.0f, MJStyle::Dim);
			break;
		}
		Gauge(P, Body + FVector2D(Picture * 0.5f - 10.0f, Picture + 78.0f), 52.0f, Fact.Battery, MJStyle::BatteryColour(Fact.Battery), MJ::S(TEXT("hud.truck.battery")), 7.0f);
		P.Text(Body + FVector2D(Picture * 0.5f + 62.0f, Picture + 46.0f), MJ::S(TEXT("robot.now")), 1, 14.5f, MJStyle::Dim);
		P.Wrapped(Body + FVector2D(Picture * 0.5f + 62.0f, Picture + 68.0f), Picture * 0.6f, GameMode->TaskText(Device.Index).ToString(), 1, 17.5f, MJStyle::Ink);

		const FVector2D List = Body + FVector2D(Picture + 34.0f, 0.0f);
		const float ListW = PaneWidth - Picture - 34.0f;
		TArray<FMJAgencyLine> Sheet;
		MJAgency::Lines(Fact, Sheet);
		// Brief 3.35 AGENCY. One left column holds the controls (up / down on a priority, - / + on the passive and the tactic),
		// then the tick box, then the drop-down. Titles sit at the scale of the Comp's other labels.
		const float CtrlX = 10.0f;     // left edge of the controls column
		const float TickX = 100.0f;    // the tick box
		const float FieldX = 140.0f;   // the drop-down / the text
		FVector2D MenuField = FVector2D::ZeroVector; // where the open drop-down hangs from
		float MenuFieldW = 0.0f;
		int32 MenuBox = -1;
		float SheetY = List.Y;
		for (int32 n = 0; n < Sheet.Num(); ++n)
		{
			const FMJAgencyLine& SheetLine = Sheet[n];
			if (!SheetLine.Tier.IsEmpty())
			{
				if (n > 0) { SheetY += 12.0f; }
				P.Text(FVector2D(List.X, SheetY), SheetLine.Tier, 1, 15.5f, MJStyle::Dim);
				SheetY += 24.0f;
				if (!SheetLine.TierHelp.IsEmpty())
				{
					P.Text(FVector2D(List.X, SheetY), SheetLine.TierHelp, 0, 14.5f, MJStyle::Dim);
					SheetY += 22.0f;
				}
			}
			const bool bThis = Focus != EMJCompFocus::List && PC->CompRow == n;
			const bool bHeld = bThis && Focus == EMJCompFocus::Grab && SheetLine.bArrows;
			const float Height = SheetLine.bLocked ? 30.0f : (SheetLine.bRange ? 66.0f : (SheetLine.bArrows ? 52.0f : 46.0f));
			const FVector2D Row(List.X, SheetY);
			const float Wash = SheetLine.bLocked ? 0.03f : (bThis ? 0.11f : 0.05f);
			P.RBox(Row, FVector2D(ListW, Height), SheetLine.bLocked ? 6.0f : 10.0f, bHeld ? FLinearColor(0.93f, 0.42f, 0.16f, 0.22f) : FLinearColor(1, 1, 1, Wash));
			FMJPainter Q = P;
			++Q.Layer;
			const bool bDim = !SheetLine.bLocked && SheetLine.bCheck && !SheetLine.bOn;
			const FLinearColor Ink = SheetLine.bLocked ? FLinearColor(1, 1, 1, 0.38f) : (bDim ? FLinearColor(1, 1, 1, 0.3f) : MJStyle::Ink);
			const float MidY = Row.Y + (SheetLine.bRange ? 26.0f : Height * 0.5f);
			Hits.Add({ 1, n, Row, Row + FVector2D(ListW, Height) });

			// Controls column (left).
			if (SheetLine.bArrows)
			{
				const bool bCanUp = SheetLine.OrderIndex > 0;
				const bool bCanDown = SheetLine.OrderIndex < MJAgency::SlotsOf(Fact) - 1;
				const FVector2D Up = Row + FVector2D(CtrlX, MidY - Row.Y - 21.0f);
				const FVector2D Down = Up + FVector2D(44.0f, 0.0f);
				Q.Lines({ Up + FVector2D(11.0f, 28.0f), Up + FVector2D(21.0f, 16.0f), Up + FVector2D(31.0f, 28.0f) }, bCanUp ? MJStyle::Ink : FLinearColor(1, 1, 1, 0.15f), 2.5f);
				Q.Lines({ Down + FVector2D(11.0f, 16.0f), Down + FVector2D(21.0f, 28.0f), Down + FVector2D(31.0f, 16.0f) }, bCanDown ? MJStyle::Ink : FLinearColor(1, 1, 1, 0.15f), 2.5f);
				if (bCanUp) { Hits.Add({ 2, n, Up, Up + FVector2D(42.0f, 42.0f) }); }
				if (bCanDown) { Hits.Add({ 3, n, Down, Down + FVector2D(42.0f, 42.0f) }); }
			}
			if (SheetLine.bAdjust)
			{
				bool bMinus = true;
				bool bPlus = true;
				if (SheetLine.Kind == EMJLineKind::Passive)
				{
					bMinus = Fact.WakeAt > MJAgency::WakeMin + 0.01f;
					bPlus = Fact.WakeAt < MJAgency::WakeMax - 0.01f;
				}
				// Same column as the priorities' arrows: the centres match (CtrlX + 21 and CtrlX + 65).
				const FVector2D Minus(Row.X + CtrlX + 21.0f, MidY - 13.0f);
				const FVector2D Plus(Row.X + CtrlX + 65.0f, MidY - 13.0f);
				Q.TextCentred(Minus, TEXT("-"), 2, 22.0f, bMinus ? MJStyle::Ink : FLinearColor(1, 1, 1, 0.2f));
				Q.TextCentred(Plus, TEXT("+"), 2, 22.0f, bPlus ? MJStyle::Ink : FLinearColor(1, 1, 1, 0.2f));
				Hits.Add({ 6, n, Minus - FVector2D(20.0f, 18.0f), Minus + FVector2D(20.0f, 30.0f) });
				Hits.Add({ 7, n, Plus - FVector2D(20.0f, 18.0f), Plus + FVector2D(20.0f, 30.0f) });
			}

			// Tick box.
			if (SheetLine.bCheck)
			{
				const FVector2D Tick = Row + FVector2D(TickX, MidY - Row.Y - 14.0f);
				Q.Lines({ Tick, Tick + FVector2D(28.0f, 0.0f), Tick + FVector2D(28.0f, 28.0f), Tick + FVector2D(0.0f, 28.0f), Tick }, SheetLine.bOn ? MJStyle::Ink : FLinearColor(1, 1, 1, 0.45f), 2.0f);
				if (SheetLine.bOn) { Q.Lines({ Tick + FVector2D(6.0f, 14.0f), Tick + FVector2D(12.0f, 21.0f), Tick + FVector2D(23.0f, 7.0f) }, MJStyle::Accent, 3.0f); }
				Hits.Add({ 4, n, Tick - FVector2D(6.0f, 8.0f), Tick + FVector2D(34.0f, 36.0f) });
			}

			// The text, or the drop-down.
			if (SheetLine.bMenu)
			{
				const bool bOpen = MenuRow == n;
				const float FieldW = SheetLine.bRange ? 176.0f : ListW - FieldX - 12.0f;
				const FVector2D Field = Row + FVector2D(FieldX, MidY - Row.Y - 19.0f);
				Q.RBox(Field, FVector2D(FieldW, 38.0f), 8.0f, FLinearColor(1, 1, 1, bOpen ? 0.2f : 0.09f));
				Q.Text(Field + FVector2D(14.0f, 7.0f), SheetLine.Text, 1, 18.0f, Ink);
				const FVector2D Arrow = Field + FVector2D(FieldW - 24.0f, 19.0f);
				Q.Lines({ Arrow + FVector2D(-6.0f, -3.0f), Arrow + FVector2D(0.0f, 4.0f), Arrow + FVector2D(6.0f, -3.0f) }, bDim ? FLinearColor(1, 1, 1, 0.25f) : MJStyle::Ink, 2.0f);
				Hits.Add({ 8, n, Field, Field + FVector2D(FieldW, 38.0f) });
				if (bOpen)
				{
					MenuField = Field + FVector2D(0.0f, 40.0f);
					MenuFieldW = FieldW;
					MenuBox = SheetLine.OrderIndex;
				}
				if (SheetLine.bRange)
				{
					// Recharge range: pale yellow is out of range, bright yellow is where it stays. Two handles: go to a charger at the low
					// one, leave it at the high one.
					const float X0 = Field.X + FieldW + 26.0f;
					const float X1 = FMath::Max(X0 + 140.0f, Row.X + ListW - 28.0f);
					const float Wide = X1 - X0;
					const float Low = FMath::Clamp(Fact.RechargeAt, 0.0f, 100.0f);
					const float High = FMath::Clamp(MJAgency::UntilOf(Device.Index), Low, 100.0f);
					const float TrackY = Field.Y + 12.0f;
					const FLinearColor Bright(1.0f, 0.82f, 0.1f, bDim ? 0.35f : 1.0f);
					const FLinearColor Pale(1.0f, 0.82f, 0.1f, bDim ? 0.07f : 0.2f);
					const float LowX = X0 + Wide * Low / 100.0f;
					const float HighX = X0 + Wide * High / 100.0f;
					Q.RBox(FVector2D(X0, TrackY), FVector2D(Wide, 14.0f), 7.0f, Pale);
					Q.RBox(FVector2D(LowX, TrackY), FVector2D(FMath::Max(HighX - LowX, 2.0f), 14.0f), 7.0f, Bright);
					for (const float HandleX : { LowX, HighX })
					{
						Q.RBox(FVector2D(HandleX - 6.0f, TrackY - 8.0f), FVector2D(12.0f, 30.0f), 5.0f, bDim ? FLinearColor(1, 1, 1, 0.35f) : FLinearColor(1.0f, 0.97f, 0.85f, 1.0f));
					}
					Q.TextCentred(FVector2D(LowX, TrackY + 26.0f), FString::Printf(TEXT("%d%%"), FMath::RoundToInt(Low)), 1, 14.0f, MJStyle::Dim);
					Q.TextCentred(FVector2D(HighX, TrackY + 26.0f), FString::Printf(TEXT("%d%%"), FMath::RoundToInt(High)), 1, 14.0f, MJStyle::Dim);
					BarMin = FVector2D(X0, TrackY);
					BarMax = FVector2D(X1, TrackY + 14.0f);
					BarRobot = Device.Index;
				}
			}
			else
			{
				const float LabelSize = SheetLine.bLocked ? 15.0f : 18.0f;
				Q.Text(Row + FVector2D(FieldX, MidY - Row.Y - (SheetLine.bLocked ? 8.0f : 11.0f)), SheetLine.Text, 1, LabelSize, Ink);
			}
			SheetY += Height + 8.0f;
		}
		if (Focus != EMJCompFocus::List && Sheet.IsValidIndex(PC->CompRow) && SheetY < PaneBottom - 16.0f)
		{
			P.Wrapped(FVector2D(List.X, SheetY + 6.0f), ListW, Sheet[PC->CompRow].Help, 0, 16.0f, MJStyle::Dim);
		}
		// The open drop-down, on top of everything: every priority not held by another box.
		if (MenuBox >= 0)
		{
			TArray<EMJPriority> Choices;
			MJAgency::Available(Fact, MenuBox, Choices);
			FMJPainter M = P;
			M.Layer += 4;
			const float ItemH = 38.0f;
			M.RBox(MenuField, FVector2D(MenuFieldW, ItemH * Choices.Num() + 8.0f), 8.0f, FLinearColor(0.045f, 0.042f, 0.04f, 1.0f));
			++M.Layer;
			for (int32 c = 0; c < Choices.Num(); ++c)
			{
				const FVector2D Item = MenuField + FVector2D(0.0f, 4.0f + c * ItemH);
				const bool bCurrent = c == 0;
				if (bCurrent) { M.RBox(Item + FVector2D(4.0f, 0.0f), FVector2D(MenuFieldW - 8.0f, ItemH), 6.0f, FLinearColor(1, 1, 1, 0.1f)); }
				M.Text(Item + FVector2D(14.0f, 7.0f), MJAgency::PriorityName(Choices[c]), 1, 18.0f, bCurrent ? MJStyle::Accent : MJStyle::Ink);
				Hits.Add({ 9, MenuBox * 100 + (int32)Choices[c], Item, Item + FVector2D(MenuFieldW, ItemH) });
			}
		}
		break;
	}

	case EMJDevice::Truck:
	{
		const AMJTruck* Truck = GameMode->GetTruck();
		const float Picture = FMath::Min(470.0f, PaneWidth * 0.46f);
		P.Image(Body + FVector2D(PaneWidth * 0.5f - Picture * 0.5f - 60.0f, -34.0f), FVector2D(Picture, Picture), MJStyle::Image(TEXT("I_SM_Truck")), Device.bGrey ? FLinearColor(0.3f, 0.3f, 0.3f, 0.7f) : FLinearColor::White);
		if (Device.bGrey || !Truck)
		{
			P.Wrapped(Body + FVector2D(0.0f, Picture - 20.0f), PaneWidth, MJ::S(TEXT("truck.grey")), 0, 18.0f, MJStyle::Dim);
			break;
		}
		FString SourceKey;
		const float Rate = GameMode->TruckChargeRate(&SourceKey);
		const bool bCharging = Rate > 0.02f && !SourceKey.IsEmpty();
		const FLinearColor Colour = MJStyle::BatteryColour(F.TruckCharge);
		const float Low = Body.Y + Picture - 60.0f;
		const FString BatteryWord = MJ::S(Truck->bLimp ? TEXT("truck.flat") : (bCharging ? TEXT("truck.charging") : TEXT("hud.truck.battery")));
		Gauge(P, FVector2D(Body.X + 110.0f, Low + 110.0f), 96.0f, F.TruckCharge, Colour, BatteryWord, 11.0f);
		if (bCharging)
		{
			// A small sun while it takes charge, turning.
			const FVector2D Sun(Body.X + 110.0f, Low + 232.0f);
			P.Ring(Sun, 7.0f, Colour, 2.0f);
			for (int32 i = 0; i < 8; ++i)
			{
				const float Angle = (bMotion ? Now * 0.8 : 0.0) + i * PI / 4.0f;
				const FVector2D Dir(FMath::Cos(Angle), FMath::Sin(Angle));
				P.Lines({ Sun + Dir * 11.0f, Sun + Dir * 16.0f }, Colour, 2.0f);
			}
			P.Text(Sun + FVector2D(26.0f, -11.0f), MJ::S(SourceKey), 1, 15.5f, MJStyle::Dim);
		}
		const FVector2D Meters(Body.X + 280.0f, Low + 14.0f);
		const float MeterWidth = PaneWidth - 300.0f;
		float MY = 0.0f;
		MY += Meter(P, Meters + FVector2D(0.0f, MY), MeterWidth, MJ::S(TEXT("truck.tank")), F.TrailerFuel, MJIds::TrailerTank, MJStyle::Accent);
		MY += Meter(P, Meters + FVector2D(0.0f, MY), MeterWidth, MJ::S(TEXT("truck.ice")), F.TruckIce, MJIds::TruckIceRoom, FLinearColor(0.62f, 0.82f, 1.0f));
		MY += Meter(P, Meters + FVector2D(0.0f, MY), MeterWidth, MJ::S(TEXT("truck.motor")), Truck->Load() * 100.0f, 100.0f, Truck->Load() > 0.8f ? MJStyle::Warn : MJStyle::Good);
		// Readings along the bottom, like an instrument strip.
		const float Range = F.TruckCharge * 0.021f * MJIds::TruckReserve; // kilometres left at this charge
		const FString Strip[3] = {
			MJ::TF(TEXT("truck.range"), { FString::Printf(TEXT("%.1f"), Range) }).ToString(),
			MJ::TF(TEXT("truck.speed"), { Whole(FMath::Abs(Truck->SpeedMs()) * 3.6f) }).ToString(),
			MJ::TF(TEXT("truck.temp"), { Whole(-12.0f + 58.0f * Truck->Load()) }).ToString() };
		P.Box(FVector2D(Pane.X, PaneBottom - 44.0f), FVector2D(PaneWidth, 1.0f), FLinearColor(1, 1, 1, 0.1f));
		for (int32 i = 0; i < 3; ++i)
		{
			P.Text(FVector2D(Pane.X + i * PaneWidth / 3.0f, PaneBottom - 30.0f), Strip[i], 1, 16.5f, MJStyle::Ink);
		}
		break;
	}

	case EMJDevice::Fuel:
	{
		// The chain, left to right: ice at the drills, the two refineries, the truck's tank, the ship.
		P.Image(Body + FVector2D(PaneWidth - 330.0f, -30.0f), FVector2D(320.0f, 320.0f), MJStyle::Image(TEXT("I_SM_Refinery")), FLinearColor(1, 1, 1, 0.9f));
		const float Width = PaneWidth - 370.0f;
		const FLinearColor Ice(0.62f, 0.82f, 1.0f);
		float MY = 0.0f;
		for (int32 d = 0; d < 2; ++d)
		{
			const int32 Refinery = d == 0 ? 1 : 0;
			P.Text(Body + FVector2D(0.0f, MY), MJ::TF(TEXT("fuel.line"), { FString::FromInt(d + 1), FString::FromInt(Refinery + 1) }).ToString(), 2, 18.0f, MJStyle::Ink);
			P.Text(Body + FVector2D(Width - P.Measure(MJ::S(F.HasDrill(d) ? TEXT("fuel.drill.on") : TEXT("fuel.drill.off")), 1, 15.5f).X, MY + 2.0f), MJ::S(F.HasDrill(d) ? TEXT("fuel.drill.on") : TEXT("fuel.drill.off")), 1, 15.5f, F.HasDrill(d) ? MJStyle::Good : MJStyle::Dim);
			MY += 34.0f;
			MY += Meter(P, Body + FVector2D(0.0f, MY), Width, MJ::S(TEXT("fuel.ice.drill")), FMath::FloorToFloat(F.DrillIce[d]), MJIds::DrillIceRoom, Ice);
			MY += Meter(P, Body + FVector2D(0.0f, MY), Width, MJ::TF(TEXT("fuel.tank"), { FString::FromInt(Refinery + 1), Whole(FMath::CeilToFloat(F.RefineryIce[Refinery])) }).ToString(), F.RefineryFuel[Refinery], MJIds::RefineryTank, MJStyle::Accent);
			MY += 16.0f;
		}
		MY += Meter(P, Body + FVector2D(0.0f, MY), Width, MJ::S(TEXT("truck.tank")), F.TrailerFuel, MJIds::TrailerTank, MJStyle::Accent);
		const int32 ShipPct = MJStyle::TankPercent(F.ShipFuel, MJIds::ShipTank);
		const FString ShipUnit = FString::Printf(TEXT("  ·  %d%%"), ShipPct);
		MY += Meter(P, Body + FVector2D(0.0f, MY), Width, MJ::S(TEXT("fuel.ship")), F.ShipFuel, MJIds::ShipTank, F.bRefuelled ? MJStyle::Good : MJStyle::Accent, ShipUnit);
		FString FuelProgress = MJ::TF(TEXT("objective.detail.fuel"), MJStyle::FuelLineArgs(F.ShipFuel, MJIds::ShipTank, F.TrailerFuel, MJIds::TrailerTank, F.RefineryFuel[0], F.RefineryFuel[1], MJIds::RefineryTank)).ToString();
		if (F.bRefuelled)
		{
			FuelProgress += TEXT(" · ") + MJ::S(TEXT("objective.detail.board"));
		}
		MY += 6.0f;
		MY += P.Wrapped(Body + FVector2D(0.0f, MY), Width, FuelProgress, 1, 15.5f, MJStyle::Ink);
		int32 OnIce = 0;
		for (int32 i = 0; i < MJIds::NumRobots; ++i)
		{
			const AMJRobot* Each = GameMode->Robot(i);
			if (Each && (Each->Task().Kind == EMJTask::IceLoad || Each->Task().Kind == EMJTask::IceDrop)) { ++OnIce; }
		}
		P.Wrapped(Body + FVector2D(PaneWidth - 330.0f, 300.0f), 320.0f, MJ::TF(TEXT("fuel.robots"), { FString::FromInt(OnIce) }).ToString() + TEXT(" ") + MJ::S(TEXT("fuel.help")), 0, 16.5f, MJStyle::Dim);
		break;
	}

	case EMJDevice::Ship:
	{
		const float Picture = FMath::Min(460.0f, PaneBottom - Body.Y - 20.0f);
		P.Image(Body + FVector2D(-20.0f, 0.0f), FVector2D(Picture, Picture), MJStyle::Image(TEXT("I_SM_ReturnShip")));
		const FVector2D Side = Body + FVector2D(Picture + 20.0f, 10.0f);
		const int32 ShipPct = MJStyle::TankPercent(F.ShipFuel, MJIds::ShipTank);
		Gauge(P, Side + FVector2D(110.0f, 110.0f), 96.0f, (float)ShipPct, F.bRefuelled ? MJStyle::Good : MJStyle::Accent, MJ::S(F.bRefuelled ? TEXT("ship.ready") : TEXT("ship.fuel")), 11.0f);
		const FString ShipAmount = MJStyle::TankText(F.ShipFuel, MJIds::ShipTank) + FString::Printf(TEXT("  ·  %d%%"), ShipPct);
		P.TextCentred(Side + FVector2D(110.0f, 220.0f), ShipAmount, 2, 15.0f, MJStyle::Ink);
		float MY = 276.0f;
		auto Check = [&](bool bDone, const FString& Text)
		{
			if (bDone) { P.Box(Side + FVector2D(0.0f, MY + 6.0f), FVector2D(12.0f, 12.0f), MJStyle::Good); }
			else { P.Lines({ Side + FVector2D(0, MY + 6), Side + FVector2D(12, MY + 6), Side + FVector2D(12, MY + 18), Side + FVector2D(0, MY + 18), Side + FVector2D(0, MY + 6) }, MJStyle::Dim, 1.5f); }
			P.Text(Side + FVector2D(26.0f, MY), Text, 0, 18.0f, bDone ? MJStyle::Ink : MJStyle::Dim);
			MY += 30.0f * TS;
		};
		P.Text(Side + FVector2D(0.0f, MY - 34.0f), MJ::S(TEXT("ship.site")), 1, 15.0f, MJStyle::Dim);
		Check(F.DrillCount() == 2, MJ::TF(TEXT("comp.panel.drills"), { FString::FromInt(F.DrillCount()) }).ToString());
		Check(F.HubCount() == 3, MJ::TF(TEXT("comp.panel.hub"), { FString::FromInt(F.HubCount()) }).ToString());
		Check(F.IsBuilt(MJIds::TunnelMachine), MJ::S(TEXT("ship.tunnel")));
		Check(F.RobotsOnline() == MJIds::NumRobots, MJ::TF(TEXT("ship.robots"), { FString::FromInt(F.RobotsOnline()) }).ToString());
		Check(F.bRefuelled, MJ::S(TEXT("comp.panel.fuel")));
		break;
	}
	}

	// ---- What is being said, along the bottom of the window ----
	const FVector2D Foot(Win.X + ListWidth + 44.0f, Win.Y + WinSize.Y - 54.0f);
	if (bSpeaking && Settings->bSubtitles)
	{
		const bool bAwait = LineRatio < 0.0f;
		P.Box(FVector2D(Foot.X, Foot.Y - 12.0f), FVector2D(PaneWidth, 1.0f), FLinearColor(1, 1, 1, 0.1f));
		const FString Who = MJ::S(TEXT("who.") + Line.Who.ToString()) + TEXT("  ");
		const float WhoWidth = P.Measure(Who, 2, 16.5f).X;
		P.Text(Foot, Who, 2, 16.5f, MJStyle::Accent);
		const FString Words = bAwait ? MJ::TF(TEXT("hud.reply"), { MJ::KeyLabel(TEXT("Reply")) }).ToString() + TEXT("  —  ") + Line.Text.ToString() : Line.Text.ToString();
		const TArray<FString> Fit = P.Wrap(Words, PaneWidth - WhoWidth, 0, 16.5f);
		P.Text(Foot + FVector2D(WhoWidth, 0.0f), Fit.Num() ? Fit[0] + (Fit.Num() > 1 ? TEXT(" …") : TEXT("")) : FString(), 0, 16.5f, MJStyle::Ink);
	}
	else
	{
		const TCHAR* Key = Focus == EMJCompFocus::Grab ? TEXT("comp.hints.grab") : (Focus == EMJCompFocus::Panel ? (Device.Kind == EMJDevice::Robot ? TEXT("comp.hints.robot") : TEXT("comp.hints.panel")) : TEXT("comp.hints.list"));
		P.Text(Foot, MJ::S(Key), 0, 15.0f, FLinearColor(0.5f, 0.49f, 0.47f));
	}
}

void AMJHUD::PaintSheets(FMJPainter& P) const
{
	if (!bSheets)
	{
		return;
	}
	const float Margin = 16.0f;
	const float Gap = 10.0f;
	const float PaneW = (P.Size.X - Margin * 2.0f - Gap) * 0.5f;
	const float PaneH = (P.Size.Y - Margin * 2.0f - Gap) * 0.5f;
	P.Box(FVector2D::ZeroVector, P.Size, FLinearColor(0.0f, 0.0f, 0.0f, 0.42f));
	++P.Layer;

	auto PaneOrigin = [&](int32 Column, int32 Band) {
		return FVector2D(Margin + Column * (PaneW + Gap), Margin + Band * (PaneH + Gap));
	};

	const FLinearColor LockedInk(1.0f, 1.0f, 1.0f, 0.38f);
	const float RowH = 18.0f;
	const float RowGap = 2.0f;

	// Elias, top left. The only sheet that takes an order.
	{
		TArray<FMJAgencyLine> EliasRows;
		MJAgency::CrewLines(EliasRows);
		const FVector2D Origin = PaneOrigin(0, 0);
		P.RBox(Origin, FVector2D(PaneW, PaneH), 12.0f, FLinearColor(0.012f, 0.011f, 0.011f, 0.96f));
		FMJPainter Q = P;
		Q.Layer += 2;
		const FString Who = MJ::S(TEXT("who.elias"));
		const FString Duty = MJ::S(TEXT("sheet.role.elias"));
		const FString CloseKey = MJ::S(TEXT("sheet.key"));
		Q.Text(Origin + FVector2D(14.0f, 8.0f), Who, 2, 20.0f, MJStyle::Ink);
		Q.Text(Origin + FVector2D(14.0f + Q.Measure(Who, 2, 20.0f).X + 10.0f, 13.0f), Duty, 0, 13.0f, MJStyle::Dim);
		Q.Text(Origin + FVector2D(PaneW - 14.0f - Q.Measure(CloseKey, 1, 13.0f).X, 12.0f), CloseKey, 1, 13.0f, MJStyle::Dim);

		float CursorY = Origin.Y + 36.0f;
		const float InnerX = Origin.X + 10.0f;
		const float InnerW = PaneW - 20.0f;
		FVector2D MenuAt = FVector2D::ZeroVector;
		float MenuW = 0.0f;
		int32 MenuLine = -1;
		const int32 Shown = FMath::Clamp(SheetRow, 0, FMath::Max(0, EliasRows.Num() - 1));

		for (int32 n = 0; n < EliasRows.Num(); ++n)
		{
			const FMJAgencyLine& SheetLine = EliasRows[n];
			if (!SheetLine.Tier.IsEmpty())
			{
				if (n > 0) { CursorY += 4.0f; }
				Q.Text(FVector2D(InnerX, CursorY), SheetLine.Tier, 1, 12.0f, MJStyle::Dim);
				CursorY += 14.0f;
				if (!SheetLine.TierHelp.IsEmpty())
				{
					Q.Text(FVector2D(InnerX, CursorY), SheetLine.TierHelp, 0, 11.0f, FLinearColor(1, 1, 1, 0.45f));
					CursorY += 13.0f;
				}
			}
			const bool bSel = n == Shown;
			const FLinearColor Ink = SheetLine.bLocked ? LockedInk : ((SheetLine.bCheck && !SheetLine.bOn) ? FLinearColor(1, 1, 1, 0.35f) : MJStyle::Ink);
			const FVector2D RowPos(InnerX, CursorY);
			Q.RBox(RowPos, FVector2D(InnerW, RowH), 4.0f, bSel ? FLinearColor(0.93f, 0.42f, 0.16f, 0.22f) : FLinearColor(1, 1, 1, SheetLine.bLocked ? 0.03f : 0.06f));
			Hits.Add({ 20, n, RowPos, RowPos + FVector2D(InnerW, RowH) });

			float LabelX = InnerX + 6.0f;
			const float Mid = RowPos.Y + RowH * 0.5f;
			if (SheetLine.bArrows)
			{
				const bool bCanUp = SheetLine.OrderIndex > 0;
				const bool bCanDown = SheetLine.OrderIndex + 1 < MJAgency::CrewSlots;
				const FVector2D Up(InnerX + 2.0f, RowPos.Y + 1.0f);
				const FVector2D Down(InnerX + 16.0f, RowPos.Y + 1.0f);
				const FLinearColor UpInk = bCanUp ? MJStyle::Ink : FLinearColor(1, 1, 1, 0.18f);
				const FLinearColor DownInk = bCanDown ? MJStyle::Ink : FLinearColor(1, 1, 1, 0.18f);
				Q.Lines({ Up + FVector2D(3.0f, 11.0f), Up + FVector2D(7.0f, 4.0f), Up + FVector2D(11.0f, 11.0f) }, UpInk, 1.5f);
				Q.Lines({ Down + FVector2D(3.0f, 5.0f), Down + FVector2D(7.0f, 12.0f), Down + FVector2D(11.0f, 5.0f) }, DownInk, 1.5f);
				if (bCanUp) { Hits.Add({ 21, n, Up, Up + FVector2D(14.0f, 16.0f) }); }
				if (bCanDown) { Hits.Add({ 22, n, Down, Down + FVector2D(14.0f, 16.0f) }); }
				LabelX = InnerX + 34.0f;
			}
			if (SheetLine.bCheck)
			{
				const FVector2D Tick(LabelX, Mid - 6.0f);
				Q.Lines({ Tick, Tick + FVector2D(12.0f, 0.0f), Tick + FVector2D(12.0f, 12.0f), Tick + FVector2D(0.0f, 12.0f), Tick }, SheetLine.bOn ? MJStyle::Ink : FLinearColor(1, 1, 1, 0.45f), 1.4f);
				if (SheetLine.bOn) { Q.Lines({ Tick + FVector2D(2.0f, 6.0f), Tick + FVector2D(5.0f, 9.0f), Tick + FVector2D(10.0f, 3.0f) }, MJStyle::Accent, 1.6f); }
				Hits.Add({ 23, n, Tick - FVector2D(3.0f, 3.0f), Tick + FVector2D(16.0f, 16.0f) });
				LabelX += 20.0f;
			}
			if (SheetLine.bAdjust)
			{
				const FVector2D Minus(LabelX + 8.0f, Mid);
				const FVector2D Plus(LabelX + 26.0f, Mid);
				Q.TextCentred(Minus, TEXT("-"), 2, 14.0f, MJStyle::Ink);
				Q.TextCentred(Plus, TEXT("+"), 2, 14.0f, MJStyle::Ink);
				Hits.Add({ 27, n, Minus - FVector2D(9.0f, 9.0f), Minus + FVector2D(9.0f, 9.0f) });
				Hits.Add({ 26, n, Plus - FVector2D(9.0f, 9.0f), Plus + FVector2D(9.0f, 9.0f) });
				LabelX += 40.0f;
			}
			if (SheetLine.bMenu)
			{
				const float FieldW = FMath::Max(40.0f, InnerW - (LabelX - InnerX) - 6.0f);
				const FVector2D Field(LabelX, RowPos.Y + 1.0f);
				const bool bOpen = SheetMenu == n;
				Q.RBox(Field, FVector2D(FieldW, RowH - 2.0f), 3.0f, FLinearColor(1, 1, 1, bOpen ? 0.16f : 0.08f));
				Q.Text(Field + FVector2D(8.0f, 1.0f), SheetLine.Text, 1, 12.0f, Ink);
				const FVector2D Arrow = Field + FVector2D(FieldW - 12.0f, (RowH - 2.0f) * 0.5f);
				Q.Lines({ Arrow + FVector2D(-4.0f, -2.0f), Arrow + FVector2D(0.0f, 3.0f), Arrow + FVector2D(4.0f, -2.0f) }, Ink, 1.3f);
				Hits.Add({ 24, n, Field, Field + FVector2D(FieldW, RowH - 2.0f) });
				if (bOpen)
				{
					MenuAt = Field + FVector2D(0.0f, RowH);
					MenuW = FieldW;
					MenuLine = n;
				}
			}
			else
			{
				Q.Text(FVector2D(LabelX, RowPos.Y + 2.0f), SheetLine.Text, 1, 12.0f, Ink);
			}
			CursorY += RowH + RowGap;
		}

		if (EliasRows.IsValidIndex(Shown))
		{
			Q.Wrapped(FVector2D(InnerX, Origin.Y + PaneH - 32.0f), InnerW, EliasRows[Shown].Help, 0, 12.0f, MJStyle::Dim);
		}
		if (MenuLine >= 0)
		{
			TArray<EMJWork> Choices;
			MJAgency::CrewChoices(MenuLine, Choices);
			if (Choices.Num() > 0)
			{
				FMJPainter MenuPaint = P;
				MenuPaint.Layer += 8;
				const float ItemH = 20.0f;
				MenuPaint.RBox(MenuAt, FVector2D(MenuW, ItemH * Choices.Num() + 6.0f), 4.0f, FLinearColor(0.05f, 0.045f, 0.04f, 1.0f));
				++MenuPaint.Layer;
				for (int32 c = 0; c < Choices.Num(); ++c)
				{
					const FVector2D Item = MenuAt + FVector2D(0.0f, 3.0f + c * ItemH);
					if (c == 0) { MenuPaint.RBox(Item + FVector2D(3.0f, 0.0f), FVector2D(MenuW - 6.0f, ItemH), 3.0f, FLinearColor(1, 1, 1, 0.08f)); }
					const FString Label = MJ::S(FString::Printf(TEXT("sheet.name.%d"), (int32)Choices[c]));
					MenuPaint.Text(Item + FVector2D(8.0f, 2.0f), Label, 1, 12.0f, c == 0 ? MJStyle::Accent : MJStyle::Ink);
					Hits.Add({ 25, MenuLine * 100 + (int32)Choices[c], Item, Item + FVector2D(MenuW, ItemH) });
				}
			}
		}
	}

	const EMJPerson Others[3] = { EMJPerson::Lena, EMJPerson::Hiro, EMJPerson::Amara };
	const int32 Columns[3] = { 1, 0, 1 };
	const int32 Bands[3] = { 0, 1, 1 };
	for (int32 i = 0; i < 3; ++i)
	{
		FString Who;
		FString Duty;
		FString Excuse;
		TArray<FMJAgencyLine> Passives;
		MJAgency::CrewCard(Others[i], Who, Duty, Excuse, Passives);
		const FVector2D Origin = PaneOrigin(Columns[i], Bands[i]);
		P.RBox(Origin, FVector2D(PaneW, PaneH), 12.0f, FLinearColor(0.02f, 0.02f, 0.02f, 0.92f));
		Hits.Add({ 28, i, Origin, Origin + FVector2D(PaneW, PaneH) });
		FMJPainter Q = P;
		Q.Layer += 2;
		Q.Text(Origin + FVector2D(14.0f, 8.0f), Who, 2, 20.0f, LockedInk);
		Q.Text(Origin + FVector2D(14.0f + Q.Measure(Who, 2, 20.0f).X + 10.0f, 13.0f), Duty, 0, 13.0f, FLinearColor(1, 1, 1, 0.32f));
		const FString Locked = MJ::S(TEXT("charsel.locked"));
		Q.Text(Origin + FVector2D(PaneW - 14.0f - Q.Measure(Locked, 1, 12.0f).X, 14.0f), Locked, 1, 12.0f, FLinearColor(1, 1, 1, 0.32f));
		float CursorY = Origin.Y + 40.0f;
		const float InnerX = Origin.X + 14.0f;
		const float InnerW = PaneW - 28.0f;
		for (const FMJAgencyLine& SheetLine : Passives)
		{
			if (!SheetLine.Tier.IsEmpty())
			{
				Q.Text(FVector2D(InnerX, CursorY), SheetLine.Tier, 1, 12.0f, FLinearColor(1, 1, 1, 0.32f));
				CursorY += 16.0f;
			}
			Q.Text(FVector2D(InnerX, CursorY), SheetLine.Text, 1, 14.0f, LockedInk);
			CursorY += 18.0f;
			if (!SheetLine.Help.IsEmpty())
			{
				CursorY += Q.Wrapped(FVector2D(InnerX, CursorY), InnerW, SheetLine.Help, 0, 12.0f, FLinearColor(1, 1, 1, 0.32f));
				CursorY += 8.0f;
			}
		}
		CursorY += 6.0f;
		Q.Text(FVector2D(InnerX, CursorY), MJ::S(TEXT("sheet.tier.priorities")), 1, 12.0f, FLinearColor(1, 1, 1, 0.32f));
		CursorY += 18.0f;
		Q.Wrapped(FVector2D(InnerX, CursorY), InnerW, Excuse, 0, 13.0f, LockedInk);
	}
}
