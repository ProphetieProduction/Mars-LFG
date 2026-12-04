#include "MJUi.h"
#include "MJCore.h"
#include "MJAudio.h"
#include "MJGameMode.h"
#include "MJPlayer.h"
#include "MJSuitDoll.h"
#include "MJAgency.h"
#include "MJMap.h"
#include "MJWorld.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Fonts/CompositeFont.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "ImageUtils.h"
#include "Engine/Texture2D.h"
#include "Brushes/SlateRoundedBoxBrush.h"

// ---------------------------------------------------------------------------------------------
// Style

FSlateFontInfo MJStyle::Font(int32 Weight, float Size)
{
	static TSharedPtr<FCompositeFont> Composite;
	if (!Composite.IsValid())
	{
		Composite = MakeShared<FStandaloneCompositeFont>();
		const FString Dir = MJ::FontDir();
		Composite->DefaultTypeface.AppendFont(TEXT("Regular"), Dir / TEXT("ChakraPetch-Regular.ttf"), EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
		Composite->DefaultTypeface.AppendFont(TEXT("Medium"), Dir / TEXT("ChakraPetch-Medium.ttf"), EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
		Composite->DefaultTypeface.AppendFont(TEXT("SemiBold"), Dir / TEXT("ChakraPetch-SemiBold.ttf"), EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
		// Weight 3, MJStyle::Readout (brief 3.3): the helmet's own readout, a monospaced face for the objectives and the suit.
		Composite->DefaultTypeface.AppendFont(TEXT("Readout"), Dir / TEXT("ShareTechMono-Regular.ttf"), EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
	}
	static const FName Names[] = { TEXT("Regular"), TEXT("Medium"), TEXT("SemiBold"), TEXT("Readout") };
	return FSlateFontInfo(Composite, FMath::Max(6, FMath::RoundToInt32(Size)), Names[FMath::Clamp(Weight, 0, 3)]);
}

namespace
{
	const FSlateBrush* White()
	{
		return FCoreStyle::Get().GetBrush("WhiteBrush");
	}

	FVector2D MeasureUnits(const FString& String, int32 Weight, float FontSize, float TextScale)
	{
		// Measured at a fixed size, so the result is in 1080p units whatever the window is.
		const TSharedRef<FSlateFontMeasure> Service = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		return FVector2D(Service->Measure(String, MJStyle::Font(Weight, FontSize * 0.75f * TextScale)));
	}

	float SettingsTextScale()
	{
		const UMJUserSettings* Settings = UMJUserSettings::Get();
		return Settings ? Settings->TextScale() : 1.0f;
	}

	bool MotionAllowed()
	{
		const UMJUserSettings* Settings = UMJUserSettings::Get();
		return !Settings || Settings->MotionAllowed();
	}
}

// ---------------------------------------------------------------------------------------------
// Painter

void FMJPainter::Box(FVector2D Pos, FVector2D BoxSize, const FLinearColor& Colour) const
{
	FSlateDrawElement::MakeBox(Out, Layer, Geo.ToPaintGeometry(FVector2f(BoxSize * U), FSlateLayoutTransform(FVector2f(Pos * U))), White(), ESlateDrawEffect::None, Colour);
}

void FMJPainter::Text(FVector2D Pos, const FString& String, int32 Weight, float FontSize, const FLinearColor& Colour) const
{
	if (String.IsEmpty() || Colour.A <= 0.004f)
	{
		return;
	}
	const FSlateFontInfo Font = MJStyle::Font(Weight, FontSize * 0.75f * U * TextScale);
	FSlateDrawElement::MakeText(Out, Layer, Geo.ToPaintGeometry(FVector2f(Geo.GetLocalSize()), FSlateLayoutTransform(FVector2f(Pos * U))), String, Font, ESlateDrawEffect::None, Colour);
}

FVector2D FMJPainter::Measure(const FString& String, int32 Weight, float FontSize) const
{
	return MeasureUnits(String, Weight, FontSize, TextScale);
}

void FMJPainter::TextCentred(FVector2D Centre, const FString& String, int32 Weight, float FontSize, const FLinearColor& Colour) const
{
	const FVector2D Extent = Measure(String, Weight, FontSize);
	Text(FVector2D(Centre.X - Extent.X * 0.5, Centre.Y), String, Weight, FontSize, Colour);
}

TArray<FString> FMJPainter::Wrap(const FString& String, float Width, int32 Weight, float FontSize) const
{
	TArray<FString> LinesOut;
	TArray<FString> Words;
	String.ParseIntoArray(Words, TEXT(" "), true);
	FString Line;
	for (const FString& Word : Words)
	{
		const FString Candidate = Line.IsEmpty() ? Word : Line + TEXT(" ") + Word;
		if (!Line.IsEmpty() && Measure(Candidate, Weight, FontSize).X > Width)
		{
			LinesOut.Add(Line);
			Line = Word;
		}
		else
		{
			Line = Candidate;
		}
	}
	if (!Line.IsEmpty())
	{
		LinesOut.Add(Line);
	}
	return LinesOut;
}

float FMJPainter::Wrapped(FVector2D Pos, float Width, const FString& String, int32 Weight, float FontSize, const FLinearColor& Colour, bool bCentre) const
{
	const float LineHeight = FontSize * 1.38f * TextScale;
	float Y = 0.0f;
	for (const FString& Line : Wrap(String, Width, Weight, FontSize))
	{
		if (bCentre) { TextCentred(FVector2D(Pos.X + Width * 0.5, Pos.Y + Y), Line, Weight, FontSize, Colour); }
		else { Text(FVector2D(Pos.X, Pos.Y + Y), Line, Weight, FontSize, Colour); }
		Y += LineHeight;
	}
	return Y;
}

void FMJPainter::Lines(const TArray<FVector2D>& Points, const FLinearColor& Colour, float Thickness) const
{
	TArray<FVector2f> Scaled;
	Scaled.Reserve(Points.Num());
	for (const FVector2D& Point : Points)
	{
		Scaled.Add(FVector2f(Point * U));
	}
	FSlateDrawElement::MakeLines(Out, Layer, Geo.ToPaintGeometry(), Scaled, ESlateDrawEffect::None, Colour, true, Thickness * U);
}

void FMJPainter::Ring(FVector2D Centre, float Radius, const FLinearColor& Colour, float Thickness) const
{
	TArray<FVector2D> Points;
	for (int32 i = 0; i <= 40; ++i)
	{
		const float Angle = 2.0f * PI * i / 40.0f;
		Points.Add(Centre + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius);
	}
	Lines(Points, Colour, Thickness);
}

void FMJPainter::ShadeLeft(float Width, float Alpha) const
{
	TArray<FSlateGradientStop> Stops;
	Stops.Add(FSlateGradientStop(FVector2D(0.0, 0.0), FLinearColor(MJStyle::Night.R, MJStyle::Night.G, MJStyle::Night.B, Alpha)));
	Stops.Add(FSlateGradientStop(FVector2D(Width * 0.55 * U, 0.0), FLinearColor(MJStyle::Night.R, MJStyle::Night.G, MJStyle::Night.B, Alpha * 0.8f)));
	Stops.Add(FSlateGradientStop(FVector2D(Width * U, 0.0), FLinearColor(MJStyle::Night.R, MJStyle::Night.G, MJStyle::Night.B, 0.0f)));
	FSlateDrawElement::MakeGradient(Out, Layer, Geo.ToPaintGeometry(FVector2f(Width * U, Geo.GetLocalSize().Y), FSlateLayoutTransform()), Stops, Orient_Vertical, ESlateDrawEffect::None);
}

// ---------------------------------------------------------------------------------------------
// Layout

FMJLayout FMJLayout::For(const FMJScreen& Screen, const FMJPainter& P)
{
	FMJLayout L;
	L.RowHeight = 44.0f * P.TextScale;
	const bool bTabs = Screen.Tabs.Num() > 0;
	if (Screen.Body.Num() > 0)
	{
		L.BodyBottom = 1080.0f - 150.0f - Screen.Items.Num() * L.RowHeight;
		L.ItemsTop = L.BodyBottom + 30.0f;
	}
	else
	{
		L.ItemsTop = bTabs ? 318.0f : (Screen.Title.IsEmpty() ? 380.0f : 300.0f);
		// Long lists start higher so that everything fits.
		const float Needed = Screen.Items.Num() * L.RowHeight;
		L.ItemsTop = FMath::Min(L.ItemsTop, 960.0f - Needed);
	}
	float X = L.X;
	for (const FText& Tab : Screen.Tabs)
	{
		const float Width = P.Measure(Tab.ToString(), 1, 21.0f).X;
		L.TabSpans.Add(FVector2D(X, X + Width));
		X += Width + 34.0f;
	}
	return L;
}

// ---------------------------------------------------------------------------------------------
// Root widget

void SMJRoot::Construct(const FArguments& InArgs, AMJHUD* InOwner)
{
	Owner = InOwner;
}

namespace
{
	FMJPainter MakePainter(FSlateWindowElementList& Out, const FGeometry& Geo, int32 Layer)
	{
		const float U = Geo.GetLocalSize().Y / 1080.0f;
		return FMJPainter{ Out, Geo, Layer, U, SettingsTextScale(), FVector2D(Geo.GetLocalSize().X / U, 1080.0) };
	}

	// Card screens: pictures side by side, centred, a portrait each (3:4).
	constexpr float CardW = 400.0f, CardH = 533.0f, CardGap = 56.0f, CardTop = 290.0f;
	FVector2D CardPos(const FMJScreen& S, int32 Index, const FVector2D& Size)
	{
		const int32 Count = FMath::Max(1, S.Items.Num());
		const float Total = Count * CardW + (Count - 1) * CardGap;
		return FVector2D((Size.X - Total) * 0.5f + Index * (CardW + CardGap), CardTop);
	}

	void PaintCards(const AMJHUD* Hud, const FMJEntry& Entry, FMJPainter& P)
	{
		const FMJScreen& S = Entry.Screen;
		const bool bMotion = MotionAllowed();
		P.Box(FVector2D::ZeroVector, P.Size, FLinearColor(MJStyle::Night.R, MJStyle::Night.G, MJStyle::Night.B, 0.82f));
		++P.Layer;
		const float Mid = P.Size.X * 0.5f;
		P.TextCentred(FVector2D(Mid, 82.0f), S.Title.ToString(), 2, 50.0f, MJStyle::Ink);
		if (!S.Subtitle.IsEmpty())
		{
			P.TextCentred(FVector2D(Mid, 150.0f), S.Subtitle.ToString(), 1, 20.0f, MJStyle::Accent);
		}
		for (int32 i = 0; i < S.Items.Num(); ++i)
		{
			const FMJItem& Item = S.Items[i];
			const bool bSelected = i == Entry.Selected;
			const float Appear = bMotion ? FMath::Clamp((Entry.Age - i * 0.08f) / 0.3f, 0.0f, 1.0f) : 1.0f;
			if (Appear <= 0.0f)
			{
				continue;
			}
			const FVector2D Pos = CardPos(S, i, P.Size) + FVector2D(0.0f, (bSelected ? -12.0f : 0.0f) + (1.0f - Appear) * 30.0f);
			const float CX = Pos.X + CardW * 0.5f;
			auto Fade = [Appear](FLinearColor C) { C.A *= Appear; return C; };
			// The mode's name over its picture, and its short line.
			P.TextCentred(FVector2D(CX, Pos.Y - 96.0f), Item.Label.ToString(), 2, 36.0f, Fade(bSelected ? MJStyle::Ink : MJStyle::Dim));
			P.TextCentred(FVector2D(CX, Pos.Y - 42.0f), Item.Tag.ToString(), 1, 18.0f, Fade(bSelected ? MJStyle::Accent : FLinearColor(0.5f, 0.49f, 0.47f)));
			// Frame, picture.
			if (bSelected) { P.RBox(Pos - FVector2D(5.0f, 5.0f), FVector2D(CardW + 10.0f, CardH + 10.0f), 12.0f, Fade(MJStyle::Accent)); }
			else { P.RBox(Pos - FVector2D(2.0f, 2.0f), FVector2D(CardW + 4.0f, CardH + 4.0f), 9.0f, Fade(FLinearColor(1.0f, 1.0f, 1.0f, 0.14f))); }
			++P.Layer;
			if (const FSlateBrush* Picture = MJStyle::Image(Item.Image))
			{
				const float Lit = bSelected ? 1.0f : 0.45f;
				P.Image(Pos, FVector2D(CardW, CardH), Picture, Fade(FLinearColor(Lit, Lit, Lit, 1.0f)));
			}
			else
			{
				P.Box(Pos, FVector2D(CardW, CardH), Fade(MJStyle::Panel));
			}
			++P.Layer;
			// The company's risk rating along the bottom of the picture.
			if (Item.Rating > 0)
			{
				const FVector2D Strip(Pos.X, Pos.Y + CardH - 46.0f);
				P.Box(Strip, FVector2D(CardW, 46.0f), Fade(FLinearColor(0.0f, 0.0f, 0.0f, 0.55f)));
				++P.Layer;
				P.Text(Strip + FVector2D(18.0f, 12.0f), MJ::S(TEXT("mode.risk")), 1, 15.0f, Fade(MJStyle::Ink));
				for (int32 Pip = 0; Pip < 3; ++Pip)
				{
					const bool bOn = Pip < Item.Rating;
					P.Box(Strip + FVector2D(CardW - 96.0f + Pip * 26.0f, 15.0f), FVector2D(18.0f, 16.0f), Fade(bOn ? MJStyle::Accent : FLinearColor(1.0f, 1.0f, 1.0f, 0.18f)));
				}
				--P.Layer;
			}
			P.Layer -= 2;
		}
		P.Layer += 3;
		// What the chosen mode means, under the cards.
		if (S.Items.IsValidIndex(Entry.Selected))
		{
			const FMJItem& Item = S.Items[Entry.Selected];
			const float Width = FMath::Min(1240.0f, P.Size.X - 120.0f);
			const float Top = CardTop + CardH + 36.0f;
			const float Used = P.Wrapped(FVector2D(Mid - Width * 0.5f, Top), Width, Item.Help.ToString(), 0, 21.0f, MJStyle::Ink, true);
			P.Wrapped(FVector2D(Mid - Width * 0.5f, Top + Used + 8.0f), Width, Item.Note.ToString(), 1, 18.0f, MJStyle::Accent, true);
		}
		P.TextCentred(FVector2D(Mid, 1080.0f - 52.0f), MJ::S(TEXT("menu.hints.cards")), 0, 16.0f, FLinearColor(0.5f, 0.49f, 0.47f, 0.9f));
	}

	void PaintScreen(const AMJHUD* Hud, const FMJEntry& Entry, FMJPainter& P)
	{
		const FMJScreen& S = Entry.Screen;
		if (S.bCards)
		{
			PaintCards(Hud, Entry, P);
			return;
		}
		const FMJLayout L = FMJLayout::For(S, P);
		const bool bMotion = MotionAllowed();
		if (S.Id == TEXT("Main"))
		{
			// The version, small, in the bottom right corner of the main menu.
			const FString Tag = TEXT("v") + MJ::Version();
			const FVector2D Extent = P.Measure(Tag, 0, 16.0f);
			P.Text(FVector2D(P.Size.X - Extent.X - 40.0f, P.Size.Y - Extent.Y - 28.0f), Tag, 0, 16.0f, MJStyle::Dim);
		}

		if (S.bFullShade)
		{
			P.Box(FVector2D::ZeroVector, P.Size, FLinearColor(MJStyle::Night.R, MJStyle::Night.G, MJStyle::Night.B, 0.6f));
		}
		P.ShadeLeft(FMath::Max(1250.0f, P.Size.X * 0.66f), 0.9f);
		++P.Layer;

		// Title block
		float Y = 150.0f;
		if (!S.Title.IsEmpty())
		{
			P.Text(FVector2D(L.X, Y), S.Title.ToString(), 2, 54.0f, MJStyle::Ink);
			Y += 70.0f * P.TextScale;
		}
		if (!S.Subtitle.IsEmpty() || S.Countdown > 0.0f)
		{
			FString Sub = S.Subtitle.ToString();
			if (S.Countdown > 0.0f)
			{
				Sub += FString::Printf(TEXT("  %d"), FMath::CeilToInt(Entry.CountdownLeft));
			}
			P.Box(FVector2D(L.X, Y + 13.0f), FVector2D(26.0f, 3.0f), MJStyle::Accent);
			P.Text(FVector2D(L.X + 38.0f, Y), Sub, 1, 21.0f, MJStyle::Accent);
		}

		// Tabs
		for (int32 i = 0; i < S.Tabs.Num(); ++i)
		{
			const bool bActive = i == S.Tab;
			P.Text(FVector2D(L.TabSpans[i].X, L.TabsTop), S.Tabs[i].ToString(), 1, 21.0f, bActive ? MJStyle::Ink : MJStyle::Dim);
			if (bActive)
			{
				P.Box(FVector2D(L.TabSpans[i].X, L.TabsTop + 34.0f * P.TextScale), FVector2D(L.TabSpans[i].Y - L.TabSpans[i].X, 3.0f), MJStyle::Accent);
			}
		}

		// Body (credits, report)
		if (S.Body.Num() > 0)
		{
			const float Width = FMath::Min(1000.0f, P.Size.X - 2.0f * L.X);
			// Brief 3.3: the report's list ran down under its buttons. Its text was taller than the room between the title
			// and the rows, and the fade at the bottom was measured on each line's top, so a half-faded line sat on the first
			// button and the rest was cut with no sign. Now a body that does not fit is set tighter (down to 72 %), and the
			// reading window ends a clear margin above the rows, measured on each line's bottom. Long texts (credits) scroll.
			const float Bottom = L.BodyBottom - 18.0f;
			auto Height = [&](float Fit)
			{
				float H = 0.0f;
				for (const FString& Paragraph : S.Body)
				{
					if (Paragraph.StartsWith(TEXT("@ "))) { continue; }
					const bool bHeading = Paragraph.StartsWith(TEXT("# "));
					const FString Content = (bHeading || Paragraph.StartsWith(TEXT("~ "))) ? Paragraph.RightChop(2) : Paragraph;
					const float FontSize = (bHeading ? 30.0f : 23.0f) * Fit;
					if (bHeading) { H += 18.0f * Fit; }
					H += P.Wrap(Content, Width, bHeading ? 2 : 0, FontSize).Num() * FontSize * 1.42f * P.TextScale;
					H += (Content.IsEmpty() ? 8.0f : 10.0f) * Fit;
				}
				return H;
			};
			// Set tighter only when that makes it all fit; a text too long even then (the credits) keeps its size and scrolls.
			float Fit = 1.0f;
			const float BodyRoom = Bottom - L.BodyTop;
			if (Height(1.0f) > BodyRoom && Height(0.72f) <= BodyRoom)
			{
				float Lo = 0.72f, Hi = 1.0f;
				for (int32 Step = 0; Step < 6; ++Step) { const float Mid = 0.5f * (Lo + Hi); (Height(Mid) <= BodyRoom ? Lo : Hi) = Mid; }
				Fit = Lo;
			}
			float Line = L.BodyTop - Entry.Scroll;
			for (const FString& Paragraph : S.Body)
			{
				// "@ <name>": a picture of Content/Data/Ui, fixed to the right of the text, not scrolled (the report's
				// Earth poster after a lift-off, brief 3.2 point 28). Left out when the window is too narrow for it.
				if (Paragraph.StartsWith(TEXT("@ ")))
				{
					const FSlateBrush* Picture = MJStyle::Image(Paragraph.RightChop(2));
					const float Left = L.X + Width + 90.0f;
					const float Room = P.Size.X - Left - 70.0f;
					if (Picture && Picture->ImageSize.Y > 0.0f && Room >= 240.0f)
					{
						const float Aspect = Picture->ImageSize.X / Picture->ImageSize.Y;
						float H = FMath::Min(620.0f, L.BodyBottom - L.BodyTop);
						float W = H * Aspect;
						if (W > Room) { W = Room; H = W / Aspect; }
						const float Shown = bMotion ? FMath::Clamp((Entry.Age - 0.3f) / 0.8f, 0.0f, 1.0f) : 1.0f;
						const FVector2D At(Left + (Room - W) * 0.5f, L.BodyTop);
						P.Box(At - FVector2D(8.0f, 8.0f), FVector2D(W + 16.0f, H + 16.0f), FLinearColor(0.02f, 0.02f, 0.025f, 0.85f * Shown));
						P.Image(At, FVector2D(W, H), Picture, FLinearColor(1.0f, 1.0f, 1.0f, Shown));
					}
					continue;
				}
				const bool bHeading = Paragraph.StartsWith(TEXT("# "));
				const bool bDim = Paragraph.StartsWith(TEXT("~ ")); // what could have been done: in grey (the score sheet, 24h)
				const FString Content = (bHeading || bDim) ? Paragraph.RightChop(2) : Paragraph;
				const float FontSize = (bHeading ? 30.0f : 23.0f) * Fit;
				if (bHeading) { Line += 18.0f * Fit; }
				for (const FString& Wrapped : P.Wrap(Content, Width, bHeading ? 2 : 0, FontSize))
				{
					// Fade at the edges of the reading window; at the bottom, on the line's bottom edge.
					const float LineBottom = Line + FontSize * 1.2f * P.TextScale;
					const float EdgeTop = FMath::Clamp((Line - (L.BodyTop - 30.0f)) / 30.0f, 0.0f, 1.0f);
					const float EdgeBottom = FMath::Clamp((Bottom - LineBottom) / 30.0f + 1.0f, 0.0f, 1.0f);
					const float Alpha = FMath::Min(EdgeTop, EdgeBottom);
					if (Alpha > 0.0f)
					{
						FLinearColor Colour = bHeading ? MJStyle::Accent : (bDim ? FLinearColor(1.0f, 1.0f, 1.0f, 0.38f) : MJStyle::Ink);
						Colour.A *= Alpha;
						P.Text(FVector2D(L.X, Line), Wrapped, bHeading ? 2 : 0, FontSize, Colour);
					}
					Line += FontSize * 1.42f * P.TextScale;
				}
				Line += (Content.IsEmpty() ? 8.0f : 10.0f) * Fit;
			}
			// More below the window: a small arrow says so (wheel or arrows to read on).
			if (Line > Bottom + 4.0f)
			{
				const FVector2D Tip(L.X + 8.0f, Bottom + 12.0f);
				FLinearColor Arrow = MJStyle::Accent;
				Arrow.A = 0.8f;
				P.Lines({ Tip + FVector2D(-7.0f, -6.0f), Tip, Tip + FVector2D(7.0f, -6.0f) }, Arrow, 2.0f);
			}
		}

		// Rows: they come in one after the other.
		for (int32 i = 0; i < S.Items.Num(); ++i)
		{
			const FMJItem& Item = S.Items[i];
			const float Appear = bMotion ? FMath::Clamp((Entry.Age - i * 0.045f) / 0.2f, 0.0f, 1.0f) : 1.0f;
			if (Appear <= 0.0f)
			{
				continue;
			}
			const bool bSelected = i == Entry.Selected;
			const float RowY = L.ItemsTop + i * L.RowHeight;
			const float Shift = (bSelected ? 16.0f : 0.0f) - (1.0f - Appear) * 18.0f;
			const bool bGrey = !Item.bEnabled || Item.bLocked;
			FLinearColor Colour = bGrey ? FLinearColor(0.42f, 0.41f, 0.4f) : (bSelected ? MJStyle::Ink : MJStyle::Dim);
			Colour.A = Appear * (bGrey ? 0.6f : 1.0f);
			if (bSelected)
			{
				P.Box(FVector2D(L.X - 22.0f, RowY + 3.0f), FVector2D(5.0f, L.RowHeight - 12.0f), MJStyle::Accent);
				P.Box(FVector2D(L.X - 17.0f, RowY + 3.0f), FVector2D(900.0f, L.RowHeight - 12.0f), FLinearColor(1.0f, 1.0f, 1.0f, 0.045f));
			}
			P.Text(FVector2D(L.X + Shift, RowY + 4.0f), Item.Label.ToString(), bSelected ? 2 : 1, 26.0f, Colour);
			if (Item.bLocked)
			{
				// A small padlock after the label: a body and a shackle.
				const float LabelW = P.Measure(Item.Label.ToString(), bSelected ? 2 : 1, 26.0f).X;
				const FVector2D Lock(L.X + Shift + LabelW + 16.0f, RowY + 9.0f);
				P.Lines({ Lock + FVector2D(2.0f, 8.0f), Lock + FVector2D(2.0f, 3.0f), Lock + FVector2D(5.0f, 0.0f), Lock + FVector2D(9.0f, 0.0f), Lock + FVector2D(12.0f, 3.0f), Lock + FVector2D(12.0f, 8.0f) }, Colour, 2.0f);
				P.Box(Lock + FVector2D(-1.0f, 8.0f), FVector2D(16.0f, 12.0f), Colour);
			}
			if (Item.Value)
			{
				const bool bColumn = bSelected && Item.Value2 && Entry.Column == 0;
				FString Value = Item.Value().ToString();
				if (bSelected && Item.OnAdjust) { Value = TEXT("‹  ") + Value + TEXT("  ›"); }
				FLinearColor ValueColour = (bSelected && (!Item.Value2 || bColumn)) ? MJStyle::Accent : Colour;
				ValueColour.A = Colour.A;
				P.Text(FVector2D(L.X + L.ValueX, RowY + 6.0f), Value, 1, 23.0f, ValueColour);
			}
			if (Item.Value2)
			{
				FLinearColor ValueColour = (bSelected && Entry.Column == 1) ? MJStyle::Accent : Colour;
				ValueColour.A = Colour.A;
				P.Text(FVector2D(L.X + L.Value2X, RowY + 6.0f), Item.Value2().ToString(), 1, 23.0f, ValueColour);
			}
		}

		// Help for the chosen row, then the navigation reminder.
		if (S.Items.IsValidIndex(Entry.Selected))
		{
			const float HelpY = L.ItemsTop + S.Items.Num() * L.RowHeight + 14.0f;
			const FMJItem& Chosen = S.Items[Entry.Selected];
			if (Chosen.bLocked)
			{
				// The company card: a framed note instead of a plain help line.
				const TArray<FString> CardLines = P.Wrap(Chosen.Help.ToString(), 820.0f, 1, 21.0f);
				const float HelpCardH = CardLines.Num() * 21.0f * 1.45f * P.TextScale + 28.0f;
				P.Box(FVector2D(L.X - 8.0f, HelpY - 6.0f), FVector2D(850.0f, HelpCardH), FLinearColor(0.02f, 0.02f, 0.025f, 0.8f));
				P.Box(FVector2D(L.X - 8.0f, HelpY - 6.0f), FVector2D(4.0f, HelpCardH), MJStyle::Accent);
				P.Wrapped(FVector2D(L.X + 12.0f, HelpY + 6.0f), 820.0f, Chosen.Help.ToString(), 1, 21.0f, MJStyle::Ink);
			}
			else
			{
				P.Wrapped(FVector2D(L.X, HelpY), 900.0f, Chosen.Help.ToString(), 0, 19.0f, MJStyle::Dim);
			}
		}
		const FString Hints = Hud->Capture() == EMJCapture::Listening ? MJ::S(TEXT("menu.hints.capture")) : MJ::S(S.Tabs.Num() ? TEXT("menu.hints.tabs") : TEXT("menu.hints"));
		P.Text(FVector2D(L.X, 1080.0f - 58.0f), Hints, 0, 16.0f, FLinearColor(0.5f, 0.49f, 0.47f, 0.9f));
	}
}

int32 SMJRoot::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const AMJHUD* Hud = Owner.Get();
	if (!Hud)
	{
		return LayerId;
	}
	FMJPainter P = MakePainter(OutDrawElements, AllottedGeometry, LayerId);
	if (Hud->HudVisible())
	{
		Hud->PaintHud(P);
		P.Layer += 6;
		Hud->PaintComp(P);
		P.Layer += 8;
		Hud->PaintSheets(P);
	}
	else
	{
		Hud->PaintCineLine(P);
	}
	P.Layer += 4;
	const bool bFilm = Hud->TopId() == TEXT("Movie");
	if (const FMJEntry* Entry = Hud->Top(); Entry && !bFilm)
	{
		PaintScreen(Hud, *Entry, P);
	}
	P.Layer += 4;
	FText ToastText;
	if (Hud->CurrentToast(ToastText))
	{
		const FVector2D Extent = P.Measure(ToastText.ToString(), 1, 20.0f);
		// In the cab the truck gauges fill the lower right and end near y 832. The note used to sit on the ice row.
		// On foot it stays at the lower right, clear of the objective list.
		const AMJPlayerController* ToastDriver = Hud->Player();
		const bool bToastWhileDriving = ToastDriver && ToastDriver->Mode() == EMJPlayerMode::Truck;
		const float ToastRowY = bToastWhileDriving ? (812.0f - Extent.Y) : (1080.0f - 96.0f);
		const FVector2D Pos(P.Size.X - Extent.X - 70.0f, ToastRowY);
		P.Box(Pos - FVector2D(18.0f, 8.0f), Extent + FVector2D(36.0f, 18.0f), FLinearColor(0.0f, 0.0f, 0.0f, 0.55f));
		P.Box(Pos - FVector2D(18.0f, 8.0f), FVector2D(4.0f, Extent.Y + 18.0f), MJStyle::Accent);
		++P.Layer;
		P.Text(Pos, ToastText.ToString(), 1, 20.0f, MJStyle::Ink);
	}
	if (Hud->FadeAlpha() > 0.003f)
	{
		++P.Layer;
		P.Box(FVector2D::ZeroVector, P.Size, FLinearColor(0.0f, 0.0f, 0.0f, Hud->FadeAlpha()));
	}
	// A film (MJMovie.cpp) covers everything, the fade included.
	if (bFilm)
	{
		P.Layer += 2;
		MJMovie::Paint(P);
		P.Layer += 6;
	}
	P.Layer += 4;
	Hud->PaintHandoff(P);
	return P.Layer + 1;
}

FReply SMJRoot::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	AMJHUD* Hud = Owner.Get();
	if (Hud && Hud->TopId() == TEXT("Movie"))
	{
		// A film takes every key, held ones too (MJMovie.cpp).
		MJ::NoteDevice(InKeyEvent.GetKey().IsGamepadKey());
		MJMovie::Key(InKeyEvent.GetKey(), InKeyEvent.IsRepeat());
		return FReply::Handled();
	}
	if (!Hud || !Hud->HasScreens() || InKeyEvent.IsRepeat())
	{
		return FReply::Unhandled();
	}
	const FKey Key = InKeyEvent.GetKey();
	MJ::NoteDevice(Key.IsGamepadKey());
	if (Hud->Capture() == EMJCapture::Listening)
	{
		Hud->KeyCaptured(Key);
		return FReply::Handled();
	}
	// Menu navigation is common to every interface: arrows (or W/S, Z/S), Enter/Space/A, Escape/B.
	if (Key == EKeys::Up || Key == EKeys::W || Key == EKeys::Z || Key == EKeys::Gamepad_DPad_Up || Key == EKeys::Gamepad_LeftStick_Up) { Hud->Navigate(-1); }
	else if (Key == EKeys::Down || Key == EKeys::S || Key == EKeys::Gamepad_DPad_Down || Key == EKeys::Gamepad_LeftStick_Down) { Hud->Navigate(1); }
	else if (Key == EKeys::Left || Key == EKeys::Gamepad_DPad_Left || Key == EKeys::Gamepad_LeftStick_Left) { Hud->Adjust(-1); }
	else if (Key == EKeys::Right || Key == EKeys::Gamepad_DPad_Right || Key == EKeys::Gamepad_LeftStick_Right) { Hud->Adjust(1); }
	else if (Key == EKeys::Enter || Key == EKeys::SpaceBar || Key == EKeys::Gamepad_FaceButton_Bottom) { Hud->Activate(); }
	else if (Key == EKeys::Escape || Key == EKeys::Gamepad_FaceButton_Right) { Hud->Back(); }
	else if (Key == EKeys::PageUp || Key == EKeys::Gamepad_LeftShoulder) { Hud->TabBy(-1); }
	else if (Key == EKeys::PageDown || Key == EKeys::Gamepad_RightShoulder) { Hud->TabBy(1); }
	else { return FReply::Unhandled(); }
	return FReply::Handled();
}

namespace
{
	/** Row and column under a point given in 1080p units; -1 when none. */
	void HitTest(const FMJEntry& Entry, const FMJLayout& L, const FVector2D& ViewSize, FVector2D Point, int32& Row, int32& Column, int32& Tab)
	{
		Row = -1; Column = 0; Tab = -1;
		const FMJScreen& S = Entry.Screen;
		if (S.bCards)
		{
			for (int32 i = 0; i < S.Items.Num(); ++i)
			{
				const FVector2D Pos = CardPos(S, i, ViewSize);
				if (Point.X >= Pos.X && Point.X <= Pos.X + CardW && Point.Y >= Pos.Y - 110.0f && Point.Y <= Pos.Y + CardH)
				{
					Row = i;
				}
			}
			return;
		}
		if (Point.Y >= L.ItemsTop && Point.X >= L.X - 30.0f && Point.X <= L.X + 1000.0f)
		{
			const int32 Index = FMath::FloorToInt((Point.Y - L.ItemsTop) / L.RowHeight);
			if (S.Items.IsValidIndex(Index))
			{
				Row = Index;
				Column = (S.Items[Index].Value2 && Point.X >= L.X + L.Value2X - 20.0f) ? 1 : 0;
			}
		}
		for (int32 i = 0; i < L.TabSpans.Num(); ++i)
		{
			if (Point.Y >= L.TabsTop - 8.0f && Point.Y <= L.TabsTop + 44.0f && Point.X >= L.TabSpans[i].X - 10.0f && Point.X <= L.TabSpans[i].Y + 10.0f)
			{
				Tab = i;
			}
		}
	}
}

FReply SMJRoot::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	AMJHUD* Hud = Owner.Get();
	if (Hud && Hud->SliderDragging())
	{
		// A robot's recharge range: dragging a handle.
		const float U = MyGeometry.GetLocalSize().Y / 1080.0f;
		Hud->SliderMove(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()) / U);
		return FReply::Handled();
	}
	if (Hud && Hud->DollDragging())
	{
		// The Suit page: dragging turns the doll.
		Hud->DollMove(MouseEvent.GetCursorDelta().X / (MyGeometry.GetLocalSize().Y / 1080.0f));
		return FReply::Handled();
	}
	if (!Hud || !Hud->HasScreens() || MouseEvent.GetCursorDelta().IsNearlyZero() || Hud->Capture() == EMJCapture::Listening)
	{
		return FReply::Unhandled();
	}
	MJ::NoteDevice(false);
	FSlateWindowElementList* None = nullptr;
	const float U = MyGeometry.GetLocalSize().Y / 1080.0f;
	const FVector2D Point = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()) / U;
	if (Hud->TopId() == TEXT("Movie"))
	{
		MJMovie::Pointer(Point);
		return FReply::Handled();
	}
	// Layout only needs measuring; the draw list is never touched.
	FMJPainter P{ *reinterpret_cast<FSlateWindowElementList*>(&None), MyGeometry, 0, U, SettingsTextScale(), FVector2D(MyGeometry.GetLocalSize().X / U, 1080.0) };
	const FMJLayout L = FMJLayout::For(Hud->Top()->Screen, P);
	int32 Row, Column, Tab;
	HitTest(*Hud->Top(), L, P.Size, Point, Row, Column, Tab);
	if (Row >= 0)
	{
		Hud->Hover(Row, Column);
	}
	return FReply::Handled();
}

FReply SMJRoot::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	AMJHUD* Hud = Owner.Get();
	if (Hud && !Hud->HasScreens() && Hud->PointerShown())
	{
		// The Comp window: a click picks a device, a topic or a priority. The keyboard stays with the game.
		const float Units = MyGeometry.GetLocalSize().Y / 1080.0f;
		const FVector2D Click = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()) / Units;
		if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && Hud->DollPress(Click))
		{
			return FReply::Handled().CaptureMouse(AsShared()); // the Suit page's doll: hold and drag to turn it
		}
		if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && Hud->SliderPress(Click))
		{
			return FReply::Handled().CaptureMouse(AsShared()); // the recharge range: hold and drag a handle
		}
		Hud->HudClick(Click);
		return FReply::Handled();
	}
	if (!Hud || !Hud->HasScreens())
	{
		return FReply::Unhandled();
	}
	const FKey Button = MouseEvent.GetEffectingButton();
	if (Hud->Capture() == EMJCapture::Listening)
	{
		Hud->KeyCaptured(Button);
		return FReply::Handled();
	}
	if (Hud->TopId() == TEXT("Movie"))
	{
		const float Units = MyGeometry.GetLocalSize().Y / 1080.0f;
		MJMovie::Click(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()) / Units, Button);
		return FReply::Handled().SetUserFocus(AsShared(), EFocusCause::Mouse);
	}
	FSlateWindowElementList* None = nullptr;
	const float U = MyGeometry.GetLocalSize().Y / 1080.0f;
	const FVector2D Point = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()) / U;
	FMJPainter P{ *reinterpret_cast<FSlateWindowElementList*>(&None), MyGeometry, 0, U, SettingsTextScale(), FVector2D(MyGeometry.GetLocalSize().X / U, 1080.0) };
	const FMJLayout L = FMJLayout::For(Hud->Top()->Screen, P);
	int32 Row, Column, Tab;
	HitTest(*Hud->Top(), L, P.Size, Point, Row, Column, Tab);
	if (Tab >= 0)
	{
		Hud->SelectTab(Tab);
	}
	else if (Row >= 0)
	{
		Hud->Hover(Row, Column);
		const FMJItem& Item = Hud->Top()->Screen.Items[Row];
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
	}
	return FReply::Handled().SetUserFocus(AsShared(), EFocusCause::Mouse);
}

FReply SMJRoot::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	AMJHUD* Hud = Owner.Get();
	if (Hud && Hud->SliderDragging() && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		Hud->SliderRelease();
		return FReply::Handled().ReleaseMouseCapture();
	}
	if (Hud && Hud->DollDragging() && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		Hud->DollRelease();
		return FReply::Handled().ReleaseMouseCapture();
	}
	return FReply::Unhandled();
}

FReply SMJRoot::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (AMJHUD* Hud = Owner.Get())
	{
		if (Hud->TopId() == TEXT("Movie")) { MJMovie::Wheel(MouseEvent.GetWheelDelta()); } // the wheel sets the player's magnifier
		else { Hud->Scroll(-MouseEvent.GetWheelDelta() * 60.0f); }
	}
	return FReply::Handled();
}

// ---------------------------------------------------------------------------------------------
// HUD actor: owner of the screen stack

AMJHUD::AMJHUD()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bTickEvenWhenPaused = true;
}

AMJGameMode* AMJHUD::Game() const { return GetWorld() ? GetWorld()->GetAuthGameMode<AMJGameMode>() : nullptr; }
AMJPlayerController* AMJHUD::Player() const { return Cast<AMJPlayerController>(GetOwningPlayerController()); }

void AMJHUD::Ensure()
{
	if (!Root.IsValid() && GEngine && GEngine->GameViewport)
	{
		SAssignNew(Root, SMJRoot, this);
		GEngine->GameViewport->AddViewportWidgetContent(Root.ToSharedRef(), 10);
		Root->SetVisibility(EVisibility::HitTestInvisible);
	}
}

void AMJHUD::EndPlay(const EEndPlayReason::Type Reason)
{
	MJMovie::Close(false);
	MJDoll::Shutdown();
	if (Root.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(Root.ToSharedRef());
	}
	Root.Reset();
	Super::EndPlay(Reason);
}

void AMJHUD::TickGrit(float DeltaSeconds)
{
	const AMJGameMode* GameMode = GetWorld()->GetAuthGameMode<AMJGameMode>();
	const AMJPlayerController* PC = Cast<AMJPlayerController>(PlayerOwner);
	// Dust settles on the visor only while it is down: a raised mask is out of the wind, in a place with air.
	// (The impacts that cracked the visor and healed, with their tick, were removed: Prophete, 13 Nov. Stones come with point 8.)
	const bool bOut = GameMode && PC && GameMode->App() == EMJApp::Playing && (PC->Mode() == EMJPlayerMode::Foot || PC->Mode() == EMJPlayerMode::Truck) && PC->MaskDown() >= 1.0f && !PC->ThirdPerson()
		&& !GameMode->Indoors(); // section 24: the capsule's walls keep the dust off the visor too
	if (!bOut)
	{
		return;
	}
	const FMJWeatherNow& W = GameMode->WeatherNow();
	// Facing the wind, the visor takes it full on; with the wind at your back, hardly at all.
	const FVector View = PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraRotation().Vector() : FVector::ForwardVector;
	const float Facing = 0.25f + 0.75f * FMath::Clamp(FVector::DotProduct(View.GetSafeNormal2D(), -W.WindDir()), 0.0f, 1.0f);
	// The film builds up in the dust and clears very slowly by itself (a wipe is for later).
	const float Settle = W.Dust * 0.9f;
	GritFilm = Settle > GritFilm ? FMath::Min(Settle, GritFilm + 0.03f * W.Dust * Facing * DeltaSeconds) : FMath::Max(Settle, GritFilm - 0.006f * DeltaSeconds);
}

void AMJHUD::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	TickGrit(FMath::Min(DeltaSeconds, 0.1f));
	Ensure();
	if (!bInputReady && GetWorld()->GetRealTimeSeconds() > 0.2f) { bInputReady = true; bInputPending = true; }
	if (bInputReady && bInputPending) { SyncInput(); }
	const float Real = FMath::Min((float)FApp::GetDeltaTime(), 0.1f);
	if (!FMath::IsNearlyEqual(Fade, FadeTarget))
	{
		Fade = FMath::FInterpConstantTo(Fade, FadeTarget, Real, FadeSpeed);
	}
	MJMovie::Tick(Real);
	// The Suit page's doll: built, turned and captured only while the page is open; closed, it is torn down (no cost in play).
	{
		const bool bSuit = SuitPageOpen();
		MJDoll::Tick(GetWorld(), bSuit, Real, bDollDrag, MotionAllowed());
		if (!bSuit) { SuitKeyRow = -1; bDollDrag = false; }
		else if (SuitKeyRow >= 0) { PollSuitKey(); }
		// Drop the swallowed key once it is up, so the next press of it is a normal press.
		if (SuitSwallowKey.IsValid())
		{
			const AMJPlayerController* PC = Player();
			if (!PC || (!PC->IsInputKeyDown(SuitSwallowKey) && !PC->WasInputKeyJustPressed(SuitSwallowKey)))
			{
				SuitSwallowKey = FKey();
			}
		}
	}
	if (FMJEntry* Entry = Top())
	{
		Entry->Age += Real;
		if (Entry->Screen.bAutoScroll && MotionAllowed())
		{
			Entry->Scroll += Real * 34.0f;
		}
		if (Entry->Screen.Countdown > 0.0f)
		{
			Entry->CountdownLeft -= Real;
			if (Entry->CountdownLeft <= 0.0f)
			{
				const TFunction<void()> Fire = Entry->Screen.OnCountdown;
				if (Fire) { Fire(); }
			}
		}
	}
	if (AMJGameMode* GameMode = Game())
	{
		if (AMJPlayerController* PC = Player())
		{
			MJAgency::TickPlayed(*GameMode, *PC, Real);
		}
	}
	PollSheets();
}

void AMJHUD::Sound(const TCHAR* Cue) const
{
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		const bool bHover = FCString::Strcmp(Cue, TEXT("A_UI_Hover")) == 0;
		Audio->Play(Cue, 0.8f, bHover ? FMath::FRandRange(0.96f, 1.04f) : 1.0f);
	}
}

void AMJHUD::Push(TFunction<FMJScreen()> Build)
{
	Ensure();
	const FName From = TopId();
	FMJEntry Entry;
	Entry.Build = MoveTemp(Build);
	Entry.Screen = Entry.Build();
	Entry.CountdownLeft = Entry.Screen.Countdown;
	// Start on the first row that can be chosen.
	for (int32 i = 0; i < Entry.Screen.Items.Num(); ++i)
	{
		if (Entry.Screen.Items[i].bEnabled) { Entry.Selected = i; break; }
	}
	Stack.Add(MoveTemp(Entry));
	UE_LOG(LogMJ, Log, TEXT("Screen: %s -> %s"), *From.ToString(), *TopId().ToString());
	SyncInput();
}

void AMJHUD::Pop()
{
	if (Stack.Num() == 0)
	{
		return;
	}
	const FName From = TopId();
	SetCapture(EMJCapture::Idle);
	Stack.Pop();
	Rebuild();
	UE_LOG(LogMJ, Log, TEXT("Screen: %s -> %s"), *From.ToString(), *TopId().ToString());
	SyncInput();
}

void AMJHUD::CloseAll()
{
	if (Stack.Num())
	{
		UE_LOG(LogMJ, Log, TEXT("Screen: %s -> None"), *TopId().ToString());
	}
	SetCapture(EMJCapture::Idle);
	Stack.Reset();
	SyncInput();
}

void AMJHUD::Rebuild()
{
	for (FMJEntry& Entry : Stack)
	{
		Entry.Screen = Entry.Build();
		Entry.Selected = FMath::Clamp(Entry.Selected, 0, FMath::Max(0, Entry.Screen.Items.Num() - 1));
	}
}

void AMJHUD::SyncInput()
{
	Ensure();
	APlayerController* PC = GetOwningPlayerController();
	if (!PC || !Root.IsValid() || !PC->PlayerInput || !bInputReady)
	{
		bInputPending = true; // too early: applied from Tick once the player input exists
		return;
	}
	bInputPending = false;
	if (Stack.Num() > 0)
	{
		Root->SetVisibility(EVisibility::Visible);
		FInputModeUIOnly Mode;
		Mode.SetWidgetToFocus(Root);
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		PC->SetInputMode(Mode);
		PC->SetShowMouseCursor(true);
	}
	else if (bPointer)
	{
		// Comp window: the pointer is free, the keys still go to the game.
		Root->SetVisibility(EVisibility::Visible);
		FInputModeGameAndUI Mode;
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		Mode.SetHideCursorDuringCapture(false);
		PC->SetInputMode(Mode);
		PC->SetShowMouseCursor(true);
	}
	else
	{
		Root->SetVisibility(EVisibility::HitTestInvisible);
		PC->SetInputMode(FInputModeGameOnly());
		PC->SetShowMouseCursor(false);
	}
}

void AMJHUD::Navigate(int32 Direction)
{
	FMJEntry* Entry = Top();
	if (!Entry || Entry->Screen.Items.Num() == 0)
	{
		if (Entry) { Scroll(Direction * 60.0f); }
		return;
	}
	const int32 Count = Entry->Screen.Items.Num();
	int32 Index = Entry->Selected;
	for (int32 Step = 0; Step < Count; ++Step)
	{
		Index = (Index + Direction + Count) % Count;
		if (Entry->Screen.Items[Index].bEnabled) { break; }
	}
	if (Index != Entry->Selected)
	{
		Entry->Selected = Index;
		Sound(TEXT("A_UI_Hover"));
	}
}

void AMJHUD::Hover(int32 Index, int32 Column)
{
	FMJEntry* Entry = Top();
	if (Entry && Entry->Screen.Items.IsValidIndex(Index) && Entry->Screen.Items[Index].bEnabled && (Entry->Selected != Index || Entry->Column != Column))
	{
		Entry->Selected = Index;
		Entry->Column = Column;
		Sound(TEXT("A_UI_Hover"));
	}
}

void AMJHUD::Adjust(int32 Direction)
{
	FMJEntry* Entry = Top();
	if (!Entry || !Entry->Screen.Items.IsValidIndex(Entry->Selected))
	{
		return;
	}
	if (Entry->Screen.bCards)
	{
		// Cards sit side by side: left and right move between them.
		Navigate(Direction);
		return;
	}
	const FMJItem& Item = Entry->Screen.Items[Entry->Selected];
	if (Item.Value2)
	{
		Entry->Column = FMath::Clamp(Entry->Column + Direction, 0, 1);
		Sound(TEXT("A_UI_Hover"));
	}
	else if (Item.OnAdjust && Item.bEnabled)
	{
		const TFunction<void(int32)> Fire = Item.OnAdjust;
		Sound(TEXT("A_UI_Click"));
		Fire(Direction);
		Rebuild();
	}
}

void AMJHUD::Activate()
{
	FMJEntry* Entry = Top();
	if (!Entry || !Entry->Screen.Items.IsValidIndex(Entry->Selected))
	{
		return;
	}
	const FMJItem Item = Entry->Screen.Items[Entry->Selected]; // copy: the stack may change under us
	if (!Item.bEnabled)
	{
		return;
	}
	if (Item.bLocked) { Sound(TEXT("A_UI_Back")); return; } // nothing behind it
	Sound(TEXT("A_UI_Click"));
	if (Item.OnActivateColumn) { Item.OnActivateColumn(Entry->Column); }
	else if (Item.OnActivate) { Item.OnActivate(); }
	else if (Item.OnAdjust) { Item.OnAdjust(1); Rebuild(); }
}

void AMJHUD::Back()
{
	FMJEntry* Entry = Top();
	if (!Entry)
	{
		return;
	}
	Sound(TEXT("A_UI_Back"));
	const TFunction<void()> Fire = Entry->Screen.OnBack;
	if (Fire) { Fire(); }
	else if (Stack.Num() > 1) { Pop(); }
}

void AMJHUD::TabBy(int32 Direction)
{
	if (const FMJEntry* Entry = Top())
	{
		const int32 Count = Entry->Screen.Tabs.Num();
		if (Count > 0) { SelectTab((Entry->Screen.Tab + Direction + Count) % Count); }
	}
}

void AMJHUD::SelectTab(int32 Index)
{
	FMJEntry* Entry = Top();
	if (Entry && Entry->Screen.OnTab && Index != Entry->Screen.Tab)
	{
		Sound(TEXT("A_UI_Click"));
		const TFunction<void(int32)> Fire = Entry->Screen.OnTab;
		Fire(Index);
		Rebuild();
		if (FMJEntry* Now = Top()) { Now->Selected = 0; Now->Column = 0; Now->Age = 0.0f; }
	}
}

void AMJHUD::Scroll(float Amount)
{
	if (FMJEntry* Entry = Top())
	{
		Entry->Scroll = FMath::Max(0.0f, Entry->Scroll + Amount);
	}
}

void AMJHUD::SetCapture(EMJCapture Next)
{
	if (Next != CaptureState)
	{
		UE_LOG(LogMJ, Log, TEXT("Key capture: %s"), Next == EMJCapture::Listening ? TEXT("Idle -> Listening") : TEXT("Listening -> Idle"));
		CaptureState = Next;
	}
}

void AMJHUD::KeyCaptured(FKey Key)
{
	if (CaptureState != EMJCapture::Listening)
	{
		return;
	}
	// Escape cancels. A key from the wrong device is ignored.
	if (Key != EKeys::Escape && Key.IsGamepadKey() == bCaptureGamepad)
	{
		MJ::Rebind(CaptureAction, bCaptureGamepad, Key);
		Sound(TEXT("A_UI_Click"));
	}
	else if (Key != EKeys::Escape)
	{
		return;
	}
	SetCapture(EMJCapture::Idle);
	Rebuild();
}

void AMJHUD::FadeTo(float Target, float Seconds)
{
	FadeTarget = Target;
	FadeSpeed = 1.0f / FMath::Max(Seconds, 0.01f);
}

void AMJHUD::Toast(const FText& Text)
{
	ToastText = Text;
	ToastUntil = FPlatformTime::Seconds() + 2.6;
}

bool AMJHUD::CurrentToast(FText& Out) const
{
	if (FPlatformTime::Seconds() < ToastUntil)
	{
		Out = ToastText;
		return true;
	}
	return false;
}

const FSlateBrush* MJStyle::Rounded(float Radius)
{
	// Brushes are kept: draw elements point at them until the frame is rendered.
	static TMap<int32, TSharedPtr<FSlateRoundedBoxBrush>> Brushes;
	const int32 Key = FMath::RoundToInt(Radius * 4.0f);
	TSharedPtr<FSlateRoundedBoxBrush>& Brush = Brushes.FindOrAdd(Key);
	if (!Brush.IsValid())
	{
		Brush = MakeShared<FSlateRoundedBoxBrush>(FLinearColor::White, Key / 4.0f);
	}
	return Brush.Get();
}

const FSlateBrush* MJStyle::Image(const FString& Name)
{
	static TMap<FString, TSharedPtr<FSlateBrush>> Brushes;
	if (const TSharedPtr<FSlateBrush>* Known = Brushes.Find(Name))
	{
		return Known->Get();
	}
	TSharedPtr<FSlateBrush> Brush;
	FString Path = MJ::DataDir() / TEXT("Ui") / (Name + TEXT(".png"));
	if (!FPaths::FileExists(Path)) { Path = FPaths::ChangeExtension(Path, TEXT("jpg")); } // photographs (the mode cards) stay JPEG
	if (FPaths::FileExists(Path))
	{
		if (UTexture2D* Texture = FImageUtils::ImportFileAsTexture2D(Path))
		{
			Texture->AddToRoot(); // lives as long as the game
			Brush = MakeShared<FSlateBrush>();
			Brush->SetResourceObject(Texture);
			Brush->ImageSize = FVector2D(Texture->GetSizeX(), Texture->GetSizeY());
			Brush->DrawAs = ESlateBrushDrawType::Image;
		}
	}
	Brushes.Add(Name, Brush);
	return Brush.Get();
}

void MJStyle::PreloadOdette()
{
	// Same walk as the portrait's frame count: numbered PNGs until one is missing, at most 200 a set.
	auto LoadSet = [](const TCHAR* Set)
	{
		for (int32 N = 0; N < 200; ++N)
		{
			if (!Image(FString::Printf(TEXT("P_odette_%s_%02d"), Set, N)))
			{
				break;
			}
		}
	};
	LoadSet(TEXT("talk"));
	LoadSet(TEXT("idle"));
	Image(TEXT("P_odette"));
}

void FMJPainter::RBox(FVector2D Pos, FVector2D BoxSize, float Radius, const FLinearColor& Colour) const
{
	FSlateDrawElement::MakeBox(Out, Layer, Geo.ToPaintGeometry(FVector2f(BoxSize * U), FSlateLayoutTransform(FVector2f(Pos * U))), MJStyle::Rounded(Radius * U), ESlateDrawEffect::None, Colour);
}

void FMJPainter::Image(FVector2D Pos, FVector2D ImageSize, const FSlateBrush* Brush, const FLinearColor& Tint) const
{
	if (Brush)
	{
		FSlateDrawElement::MakeBox(Out, Layer, Geo.ToPaintGeometry(FVector2f(ImageSize * U), FSlateLayoutTransform(FVector2f(Pos * U))), Brush, ESlateDrawEffect::None, Tint);
	}
}

void FMJPainter::Arc(FVector2D Centre, float Radius, float From, float To, const FLinearColor& Colour, float Thickness) const
{
	if (FMath::Abs(To - From) < 0.5f)
	{
		return;
	}
	TArray<FVector2D> Points;
	const int32 Steps = FMath::Max(2, FMath::CeilToInt(FMath::Abs(To - From) / 6.0f));
	for (int32 i = 0; i <= Steps; ++i)
	{
		const float Angle = FMath::DegreesToRadians(FMath::Lerp(From, To, (float)i / Steps));
		Points.Add(Centre + FVector2D(FMath::Sin(Angle), -FMath::Cos(Angle)) * Radius);
	}
	Lines(Points, Colour, Thickness);
}

void FMJPainter::Garf(FVector2D Centre, float TileSize, float Drawn, float Pulse) const
{
	const FLinearColor Orange(0.78f, 0.15f, 0.035f); // linear values of the mark's orange
	RBox(Centre - FVector2D(TileSize, TileSize) * 0.5f, FVector2D(TileSize, TileSize), TileSize * 0.22f, Orange);
	FMJPainter Over = *this;
	++Over.Layer;
	// The core: a darker ring that breathes when Garf speaks.
	Over.Ring(Centre, TileSize * (0.17f + 0.02f * Pulse), FLinearColor(0.52f, 0.075f, 0.015f, 0.9f), TileSize * 0.035f);
	// The letter: from the upper right, round by the left, back to the right, then the bar inward.
	const float Radius = TileSize * 0.285f;
	const float Stroke = TileSize * 0.125f;
	const float Sweep = 318.0f * FMath::Clamp(Drawn / 0.8f, 0.0f, 1.0f);
	++Over.Layer;
	Over.Arc(Centre, Radius, 48.0f - Sweep, 48.0f + 0.0f, FLinearColor::White, Stroke);
	if (Drawn > 0.8f)
	{
		const float Bar = FMath::Clamp((Drawn - 0.8f) / 0.2f, 0.0f, 1.0f);
		const FVector2D Right = Centre + FVector2D(Radius + Stroke * 0.5f, Stroke * 0.42f);
		Over.Lines({ Right, Right - FVector2D((Radius + Stroke * 0.3f) * Bar, 0.0f) }, FLinearColor::White, Stroke * 0.9f);
	}
}

void AMJHUD::SetPointer(bool bShown)
{
	if (bPointer != bShown)
	{
		bPointer = bShown;
		SyncInput();
	}
}

void AMJHUD::PollSheets()
{
	AMJPlayerController* PC = Player();
	AMJGameMode* GameMode = Game();
	if (!PC || !GameMode)
	{
		return;
	}
	const bool bOk = GameMode->App() == EMJApp::Playing
		&& PC->Mode() == EMJPlayerMode::Foot
		&& PC->CompState() == EMJCompState::Closed
		&& !HasScreens()
		&& !MJMap::IsOpen()
		&& PC->Placing() < 0;
	auto ReleasePointer = [&]()
	{
		bSheets = false;
		SheetMenu = -1;
		const bool bComp = PC->CompState() != EMJCompState::Closed;
		if (!bComp && !HasScreens())
		{
			SetPointer(false);
		}
		else if (!bComp)
		{
			// A screen already owns the cursor. Clearing the flag here would call SyncInput and steal it back.
			bPointer = false;
		}
	};
	if (bSheets && !bOk)
	{
		ReleasePointer();
		return;
	}
	if (PC->WasInputKeyJustPressed(EKeys::T))
	{
		if (bSheets)
		{
			ReleasePointer();
		}
		else if (bOk)
		{
			bSheets = true;
			SheetMenu = -1;
			SheetRow = FMath::Clamp(SheetRow, 0, FMath::Max(0, MJAgency::CrewRows() - 1));
			SetPointer(true);
		}
		return;
	}
	if (!bSheets)
	{
		return;
	}
	if (PC->WasInputKeyJustPressed(EKeys::Escape))
	{
		ReleasePointer();
		return;
	}
	SheetRow = FMath::Clamp(SheetRow, 0, FMath::Max(0, MJAgency::CrewRows() - 1));
	if (PC->WasInputKeyJustPressed(EKeys::Up))
	{
		SheetMenu = -1;
		SheetRow = FMath::Max(0, SheetRow - 1);
		return;
	}
	if (PC->WasInputKeyJustPressed(EKeys::Down))
	{
		SheetMenu = -1;
		SheetRow = FMath::Min(MJAgency::CrewRows() - 1, SheetRow + 1);
		return;
	}
	TArray<FMJAgencyLine> EliasRows;
	MJAgency::CrewLines(EliasRows);
	if (!EliasRows.IsValidIndex(SheetRow))
	{
		return;
	}
	const FMJAgencyLine& Chosen = EliasRows[SheetRow];
	if (PC->WasInputKeyJustPressed(EKeys::Enter))
	{
		if (Chosen.bCheck && MJAgency::CrewToggle(SheetRow)) { Sound(TEXT("A_Comp_Confirm")); }
		else if (Chosen.bAdjust && MJAgency::CrewAdjust(SheetRow, 1)) { Sound(TEXT("A_Comp_Confirm")); }
		SheetMenu = -1;
	}
	else if (PC->WasInputKeyJustPressed(EKeys::Right))
	{
		if (Chosen.bAdjust && MJAgency::CrewAdjust(SheetRow, 1)) { Sound(TEXT("A_Comp_Confirm")); }
		else if (Chosen.bMenu)
		{
			SheetMenu = SheetRow;
			Sound(TEXT("A_UI_Click"));
		}
	}
	else if (PC->WasInputKeyJustPressed(EKeys::Left))
	{
		if (Chosen.bAdjust && MJAgency::CrewAdjust(SheetRow, -1)) { Sound(TEXT("A_Comp_Confirm")); }
		else { SheetMenu = -1; }
	}
}

bool AMJHUD::SheetClick(const FHit& Hit)
{
	if (Hit.What == 28)
	{
		Sound(TEXT("A_UI_Back"));
		return true;
	}
	const int32 ChosenLine = Hit.What == 25 ? Hit.Index / 100 : Hit.Index;
	SheetRow = ChosenLine;
	switch (Hit.What)
	{
	case 21:
		Sound(MJAgency::CrewMove(Hit.Index, -1) ? TEXT("A_Comp_Confirm") : TEXT("A_UI_Back"));
		SheetMenu = -1;
		break;
	case 22:
		Sound(MJAgency::CrewMove(Hit.Index, 1) ? TEXT("A_Comp_Confirm") : TEXT("A_UI_Back"));
		SheetMenu = -1;
		break;
	case 23:
		if (MJAgency::CrewToggle(Hit.Index)) { Sound(TEXT("A_Comp_Confirm")); }
		SheetMenu = -1;
		break;
	case 24:
		SheetMenu = SheetMenu == Hit.Index ? -1 : Hit.Index;
		Sound(TEXT("A_UI_Click"));
		break;
	case 25:
		SheetMenu = -1;
		if (MJAgency::CrewSet(ChosenLine, (EMJWork)(Hit.Index % 100))) { Sound(TEXT("A_Comp_Confirm")); }
		break;
	case 26:
		if (MJAgency::CrewAdjust(Hit.Index, 1)) { Sound(TEXT("A_Comp_Confirm")); }
		break;
	case 27:
		if (MJAgency::CrewAdjust(Hit.Index, -1)) { Sound(TEXT("A_Comp_Confirm")); }
		break;
	default:
		SheetMenu = -1;
		Sound(TEXT("A_UI_Click"));
		break;
	}
	return true;
}

bool AMJHUD::HudClick(FVector2D Point)
{
	AMJPlayerController* PC = Player();
	if (!PC)
	{
		return false;
	}
	// Later regions are drawn on top: the last match wins.
	for (int32 i = Hits.Num() - 1; i >= 0; --i)
	{
		const FHit& Hit = Hits[i];
		if (Point.X >= Hit.Min.X && Point.X <= Hit.Max.X && Point.Y >= Hit.Min.Y && Point.Y <= Hit.Max.Y)
		{
			if (Hit.What >= 20)
			{
				return SheetClick(Hit);
			}
			if (Hit.What == 8)
			{
				// A priority box's drop-down: open it, or close it when it is already open.
				MenuRow = MenuRow == Hit.Index ? -1 : Hit.Index;
				PC->CompPick(1, Hit.Index); // focus that row, as any click on it does
				Sound(TEXT("A_UI_Click"));
				return true;
			}
			if (Hit.What == 9)
			{
				// An option in the open drop-down: Index is box * 100 + priority.
				AMJGameMode* GameMode = Game();
				const TArray<FMJDevice> All = GameMode ? GameMode->Devices() : TArray<FMJDevice>();
				const int32 Box = Hit.Index / 100;
				MenuRow = -1;
				if (GameMode && GameMode->Mission && All.IsValidIndex(PC->CompDevice) && All[PC->CompDevice].Kind == EMJDevice::Robot
					&& GameMode->Mission->Facts.Robots.IsValidIndex(All[PC->CompDevice].Index))
				{
					const int32 RobotIndex = All[PC->CompDevice].Index;
					FMJRobotFact& Fact = GameMode->Mission->Facts.Robots[RobotIndex];
					if (MJAgency::SetSlot(Fact, Box, (EMJPriority)(Hit.Index % 100)))
					{
						Sound(TEXT("A_Comp_Confirm"));
						if (AMJRobot* Each = GameMode->Robot(RobotIndex)) { Each->Replan(); }
					}
				}
				return true;
			}
			MenuRow = -1;
			if (Hit.What == 6 && SuitPageOpen())
			{
				// The Suit page: the key of an equipment row. A click arms the change (the next key pressed becomes the key), a second click disarms it.
				SuitKeyRow = SuitKeyRow == Hit.Index ? -1 : Hit.Index;
				Sound(TEXT("A_UI_Click"));
				return true;
			}
			SuitKeyRow = -1;
			PC->CompPick(Hit.What, Hit.Index);
			return true;
		}
	}
	MenuRow = -1; // a click elsewhere closes an open drop-down
	SheetMenu = -1;
	return false;
}

// ---------------------------------------------------------------------------------------------
// The robot sheet's recharge range bar (brief 3.35 AGENCY).

bool AMJHUD::SliderPress(FVector2D Point)
{
	AMJGameMode* GameMode = Game();
	if (!GameMode || !GameMode->Mission || BarRobot < 0 || BarMax.X <= BarMin.X || !GameMode->Mission->Facts.Robots.IsValidIndex(BarRobot)
		|| Point.X < BarMin.X - 16.0f || Point.X > BarMax.X + 16.0f || Point.Y < BarMin.Y - 20.0f || Point.Y > BarMax.Y + 20.0f)
	{
		return false;
	}
	const float Width = BarMax.X - BarMin.X;
	const float LowX = BarMin.X + Width * GameMode->Mission->Facts.Robots[BarRobot].RechargeAt / 100.0f;
	const float HighX = BarMin.X + Width * MJAgency::UntilOf(BarRobot) / 100.0f;
	// Nearest handle; when they touch, the side of the click decides.
	BarDrag = FMath::Abs(Point.X - LowX) < FMath::Abs(Point.X - HighX) || (LowX == HighX && Point.X < LowX) ? 1 : 2;
	MenuRow = -1;
	SliderMove(Point);
	return true;
}

void AMJHUD::SliderMove(FVector2D Point)
{
	AMJGameMode* GameMode = Game();
	if (BarDrag == 0 || !GameMode || !GameMode->Mission || !GameMode->Mission->Facts.Robots.IsValidIndex(BarRobot) || BarMax.X <= BarMin.X)
	{
		return;
	}
	FMJRobotFact& Fact = GameMode->Mission->Facts.Robots[BarRobot];
	const float Percent = FMath::Clamp((Point.X - BarMin.X) / (BarMax.X - BarMin.X) * 100.0f, 0.0f, 100.0f);
	const float Low = Fact.RechargeAt;
	const float High = MJAgency::UntilOf(BarRobot);
	if (BarDrag == 1)
	{
		MJAgency::SetRange(Fact, BarRobot, FMath::Min(Percent, High - MJAgency::RangeGap), High);
	}
	else
	{
		MJAgency::SetRange(Fact, BarRobot, Low, FMath::Max(Percent, Low + MJAgency::RangeGap));
	}
}

void AMJHUD::SliderRelease()
{
	AMJGameMode* GameMode = Game();
	if (BarDrag != 0 && GameMode)
	{
		Sound(TEXT("A_Comp_Confirm"));
		if (AMJRobot* Each = GameMode->Robot(BarRobot)) { Each->Replan(); }
	}
	BarDrag = 0;
}

// ---------------------------------------------------------------------------------------------
// The Suit page (brief 3.35, DOLL): the doll's drag, and the key of an equipment row changed in place.

bool AMJHUD::SuitRebindBlocks(const AMJPlayerController* PC) const
{
	if (SuitKeyRow >= 0)
	{
		return true;
	}
	if (!PC || !SuitSwallowKey.IsValid())
	{
		return false;
	}
	// Down, or just pressed: the release frame is not included, so a Comp tap cannot arm on the way up.
	return PC->IsInputKeyDown(SuitSwallowKey) || PC->WasInputKeyJustPressed(SuitSwallowKey);
}

bool AMJHUD::SuitPageOpen() const
{
	const AMJGameMode* GameMode = Game();
	const AMJPlayerController* PC = Player();
	if (!GameMode || !PC || HasScreens() || PC->CompState() != EMJCompState::Open)
	{
		return false;
	}
	const TArray<FMJDevice> All = GameMode->Devices();
	return All.Num() > 0 && All[FMath::Clamp(PC->CompDevice, 0, All.Num() - 1)].Kind == EMJDevice::Suit;
}

bool AMJHUD::DollPress(FVector2D Point)
{
	if (!SuitPageOpen() || DollMax.X <= DollMin.X || Point.X < DollMin.X || Point.X > DollMax.X || Point.Y < DollMin.Y || Point.Y > DollMax.Y)
	{
		return false;
	}
	SuitKeyRow = -1; // a click elsewhere gives up a key change
	bDollDrag = true;
	return true;
}

void AMJHUD::DollMove(float DeltaX)
{
	MJDoll::Spin(DeltaX * 0.6f); // 1080p units to degrees: a full turn for about 600 units of drag
}

void AMJHUD::PollSuitKey()
{
	const AMJPlayerController* PC = Player();
	if (!PC || SuitKeyRow < 0 || SuitKeyRow >= MJDoll::GearCount)
	{
		SuitKeyRow = -1;
		return;
	}
	const FString Action = MJDoll::KeyAction((MJDoll::EGear)SuitKeyRow, false);
	TArray<FKey> All;
	EKeys::GetAllKeys(All);
	for (const FKey& Key : All)
	{
		if (!Key.IsValid() || Key.IsGamepadKey() || Key.IsMouseButton() || Key.IsAxis1D() || Key.IsAxis2D() || Key.IsAxis3D() || Key.IsTouch() || !PC->WasInputKeyJustPressed(Key))
		{
			continue;
		}
		// Escape cancels. Any other key is the new binding (the same store as the Keys screen). Either way the
		// press is swallowed until release, so it cannot also open, close, or pause.
		if (Key != EKeys::Escape && !Action.IsEmpty())
		{
			MJ::Rebind(Action, false, Key);
			Sound(TEXT("A_UI_Click"));
		}
		SuitSwallowKey = Key;
		SuitKeyRow = -1;
		return;
	}
}
