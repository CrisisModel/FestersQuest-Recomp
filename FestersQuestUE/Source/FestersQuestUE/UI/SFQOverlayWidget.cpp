#include "UI/SFQOverlayWidget.h"
#include "fq_core.h"
#include "Engine/Texture2D.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

/**
 * Lightweight multi-touch virtual NES gamepad overlay drawn in Slate.
 * Supports smooth thumb sliding across the 8-way D-pad while simultaneously pressing
 * B (Shoot), A (Use Item), TURBO, SELECT, or START with another finger.
 */
class SFQTouchPadWidget : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SFQTouchPadWidget) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs) {}

	void ClearTouches()
	{
		ActiveTouches.Empty();
		bMouseDown = false;
	}

	void PollInput(uint8& OutButtons, uint8& OutTurboMask) const
	{
		OutButtons = 0;
		OutTurboMask = 0;
		if (CachedSize.X < 64.0f || CachedSize.Y < 64.0f || ActiveTouches.Num() == 0)
		{
			return;
		}

		const FLayout L = ComputeLayout(CachedSize);
		for (const auto& Pair : ActiveTouches)
		{
			const FVector2D P = Pair.Value;

			// 1. Virtual 8-way D-Pad (generous outer capture radius for smooth thumb sliding)
			const FVector2D DVec = P - L.DpadCenter;
			const float DDist = DVec.Size();
			if (DDist <= L.DpadRadius * 1.45f && DDist >= L.DpadRadius * 0.16f)
			{
				const float Dead = L.DpadRadius * 0.24f;
				if (DVec.X < -Dead) OutButtons |= FQ_BTN_LEFT;
				if (DVec.X >  Dead) OutButtons |= FQ_BTN_RIGHT;
				if (DVec.Y < -Dead) OutButtons |= FQ_BTN_UP;
				if (DVec.Y >  Dead) OutButtons |= FQ_BTN_DOWN;
			}

			// 2. Action Buttons: B (Shoot), A (Item), Turbo B
			if ((P - L.BtnBCenter).Size() <= L.ActionRadius * 1.25f)
			{
				OutButtons |= FQ_BTN_B;
			}
			if ((P - L.BtnACenter).Size() <= L.ActionRadius * 1.25f)
			{
				OutButtons |= FQ_BTN_A;
			}
			if ((P - L.BtnTurboCenter).Size() <= L.TurboRadius * 1.28f)
			{
				OutTurboMask |= FQ_BTN_B;
			}

			// 3. SELECT & START pills
			if (L.SelectRect.IsInside(P))
			{
				OutButtons |= FQ_BTN_SELECT;
			}
			if (L.StartRect.IsInside(P))
			{
				OutButtons |= FQ_BTN_START;
			}
		}
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D::ZeroVector;
	}

	virtual FReply OnTouchStarted(const FGeometry& MyGeometry, const FPointerEvent& InTouchEvent) override
	{
		CachedSize = MyGeometry.GetLocalSize();
		const FVector2D LocalPos = MyGeometry.AbsoluteToLocal(InTouchEvent.GetScreenSpacePosition());
		if (!IsNearAnyControl(LocalPos))
		{
			return FReply::Unhandled();
		}
		ActiveTouches.Add(static_cast<int32>(InTouchEvent.GetPointerIndex()), LocalPos);
		return FReply::Handled();
	}

	virtual FReply OnTouchMoved(const FGeometry& MyGeometry, const FPointerEvent& InTouchEvent) override
	{
		CachedSize = MyGeometry.GetLocalSize();
		const int32 Idx = static_cast<int32>(InTouchEvent.GetPointerIndex());
		if (ActiveTouches.Contains(Idx))
		{
			ActiveTouches[Idx] = MyGeometry.AbsoluteToLocal(InTouchEvent.GetScreenSpacePosition());
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}

	virtual FReply OnTouchEnded(const FGeometry& MyGeometry, const FPointerEvent& InTouchEvent) override
	{
		const int32 Idx = static_cast<int32>(InTouchEvent.GetPointerIndex());
		if (ActiveTouches.Remove(Idx) > 0)
		{
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}

	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
		{
			return FReply::Unhandled();
		}
		CachedSize = MyGeometry.GetLocalSize();
		const FVector2D LocalPos = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());
		if (!IsNearAnyControl(LocalPos))
		{
			return FReply::Unhandled();
		}
		bMouseDown = true;
		ActiveTouches.Add(99, LocalPos);
		return FReply::Handled().CaptureMouse(SharedThis(this));
	}

	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		if (bMouseDown)
		{
			CachedSize = MyGeometry.GetLocalSize();
			ActiveTouches.Add(99, MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}

	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		if (bMouseDown && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			bMouseDown = false;
			ActiveTouches.Remove(99);
			return FReply::Handled().ReleaseMouseCapture();
		}
		return FReply::Unhandled();
	}

	virtual int32 OnPaint(
		const FPaintArgs& Args,
		const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements,
		int32 LayerId,
		const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override
	{
		CachedSize = AllottedGeometry.GetLocalSize();
		if (CachedSize.X < 64.0f || CachedSize.Y < 64.0f)
		{
			return LayerId;
		}

		const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
		const FLayout L = ComputeLayout(CachedSize);

		uint8 Buttons = 0;
		uint8 Turbo = 0;
		PollInput(Buttons, Turbo);

		auto DrawBox = [&](const FVector2D& Pos, const FVector2D& Size, const FLinearColor& Color)
		{
			FSlateDrawElement::MakeBox(
				OutDrawElements,
				LayerId,
				AllottedGeometry.ToPaintGeometry(FVector2f(Size), FSlateLayoutTransform(FVector2f(Pos))),
				WhiteBrush,
				ESlateDrawEffect::None,
				Color);
		};

		auto DrawLabel = [&](const FVector2D& Center, const FString& Text, int32 FontSize, const FLinearColor& Color)
		{
			const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle("Bold", FontSize);
			const FVector2D EstSize(Text.Len() * FontSize * 0.62f, FontSize * 1.25f);
			FSlateDrawElement::MakeText(
				OutDrawElements,
				LayerId + 1,
				AllottedGeometry.ToPaintGeometry(FVector2f(EstSize * 1.5f), FSlateLayoutTransform(FVector2f(Center - EstSize * 0.5f))),
				FText::FromString(Text),
				Font,
				ESlateDrawEffect::None,
				Color);
		};

		// 1. D-Pad Cross Arms
		const float ArmW = L.DpadRadius * 0.66f;
		const float ArmL = L.DpadRadius * 0.96f;
		const FLinearColor PadBg(0.08f, 0.11f, 0.18f, 0.44f);
		const FLinearColor PadHi(0.95f, 0.80f, 0.34f, 0.72f);

		// Base cross backdrop
		DrawBox(L.DpadCenter - FVector2D(ArmW * 0.5f, ArmL), FVector2D(ArmW, ArmL * 2.0f), PadBg);
		DrawBox(L.DpadCenter - FVector2D(ArmL, ArmW * 0.5f), FVector2D(ArmL * 2.0f, ArmW), PadBg);

		// Highlight active directional arms
		const float SegL = ArmL * 0.62f;
		DrawBox(L.DpadCenter + FVector2D(-ArmW * 0.44f, -ArmL), FVector2D(ArmW * 0.88f, SegL), (Buttons & FQ_BTN_UP) ? PadHi : FLinearColor(0.22f, 0.28f, 0.42f, 0.42f));
		DrawBox(L.DpadCenter + FVector2D(-ArmW * 0.44f, ArmL - SegL), FVector2D(ArmW * 0.88f, SegL), (Buttons & FQ_BTN_DOWN) ? PadHi : FLinearColor(0.22f, 0.28f, 0.42f, 0.42f));
		DrawBox(L.DpadCenter + FVector2D(-ArmL, -ArmW * 0.44f), FVector2D(SegL, ArmW * 0.88f), (Buttons & FQ_BTN_LEFT) ? PadHi : FLinearColor(0.22f, 0.28f, 0.42f, 0.42f));
		DrawBox(L.DpadCenter + FVector2D(ArmL - SegL, -ArmW * 0.44f), FVector2D(SegL, ArmW * 0.88f), (Buttons & FQ_BTN_RIGHT) ? PadHi : FLinearColor(0.22f, 0.28f, 0.42f, 0.42f));

		const int32 ArrowFont = FMath::Clamp(FMath::RoundToInt(L.Unit * 0.032f), 11, 20);
		DrawLabel(L.DpadCenter + FVector2D(0.0f, -ArmL * 0.68f), TEXT("^"), ArrowFont, FLinearColor(0.92f, 0.95f, 1.0f, 0.85f));
		DrawLabel(L.DpadCenter + FVector2D(0.0f,  ArmL * 0.68f), TEXT("v"), ArrowFont, FLinearColor(0.92f, 0.95f, 1.0f, 0.85f));
		DrawLabel(L.DpadCenter + FVector2D(-ArmL * 0.68f, 0.0f), TEXT("<"), ArrowFont, FLinearColor(0.92f, 0.95f, 1.0f, 0.85f));
		DrawLabel(L.DpadCenter + FVector2D( ArmL * 0.68f, 0.0f), TEXT(">"), ArrowFont, FLinearColor(0.92f, 0.95f, 1.0f, 0.85f));

		// 2. Action Buttons (B = Fire, A = Item, TURBO = Hold-to-Turbo Fire)
		auto DrawActionPad = [&](const FVector2D& Center, float Radius, const FString& Label, const FLinearColor& IdleCol, const FLinearColor& ActiveCol, bool bActive, int32 FontSz)
		{
			const FVector2D BoxSz(Radius * 1.92f, Radius * 1.92f);
			DrawBox(Center - BoxSz * 0.5f, BoxSz, FLinearColor(0.04f, 0.06f, 0.11f, 0.50f));
			const FVector2D InnerSz = BoxSz * 0.86f;
			DrawBox(Center - InnerSz * 0.5f, InnerSz, bActive ? ActiveCol : IdleCol);
			DrawLabel(Center, Label, FontSz, FLinearColor(1.0f, 1.0f, 1.0f, 0.92f));
		};

		const int32 ActionFont = FMath::Clamp(FMath::RoundToInt(L.Unit * 0.028f), 10, 18);
		const int32 SmallFont  = FMath::Clamp(FMath::RoundToInt(L.Unit * 0.024f), 9, 14);

		DrawActionPad(
			L.BtnBCenter, L.ActionRadius, TEXT("FIRE"),
			FLinearColor(0.68f, 0.18f, 0.20f, 0.52f),
			FLinearColor(0.94f, 0.30f, 0.28f, 0.85f),
			(Buttons & FQ_BTN_B) != 0, ActionFont);

		DrawActionPad(
			L.BtnACenter, L.ActionRadius, TEXT("ITEM"),
			FLinearColor(0.70f, 0.52f, 0.14f, 0.52f),
			FLinearColor(0.98f, 0.78f, 0.26f, 0.85f),
			(Buttons & FQ_BTN_A) != 0, ActionFont);

		DrawActionPad(
			L.BtnTurboCenter, L.TurboRadius, TEXT("TRB"),
			FLinearColor(0.14f, 0.52f, 0.44f, 0.52f),
			FLinearColor(0.24f, 0.86f, 0.66f, 0.85f),
			(Turbo & FQ_BTN_B) != 0, SmallFont);

		// 3. PAUSE (Select) & MENU (Start) pills (bottom center)
		auto DrawPill = [&](const FBox2D& Rect, const FString& Label, bool bActive)
		{
			DrawBox(Rect.Min, Rect.GetSize(), bActive ? FLinearColor(0.32f, 0.62f, 0.96f, 0.80f) : FLinearColor(0.10f, 0.14f, 0.24f, 0.54f));
			DrawLabel(Rect.GetCenter(), Label, SmallFont, FLinearColor(0.92f, 0.95f, 1.0f, 0.90f));
		};

		DrawPill(L.SelectRect, TEXT("PAUSE"), (Buttons & FQ_BTN_SELECT) != 0);
		DrawPill(L.StartRect,  TEXT("MENU"),  (Buttons & FQ_BTN_START) != 0);

		return LayerId + 2;
	}

private:
	struct FLayout
	{
		float Unit = 600.0f;
		FVector2D DpadCenter;
		float DpadRadius = 90.0f;
		FVector2D BtnBCenter;
		FVector2D BtnACenter;
		FVector2D BtnTurboCenter;
		float ActionRadius = 46.0f;
		float TurboRadius = 34.0f;
		FBox2D SelectRect;
		FBox2D StartRect;
	};

	static FLayout ComputeLayout(const FVector2D& Size)
	{
		FLayout L;
		L.Unit = FMath::Clamp(FMath::Min(Size.X, Size.Y), 360.0f, 1080.0f);
		const float MarginX = FMath::Max(Size.X * 0.045f, 28.0f);
		const float MarginY = FMath::Max(Size.Y * 0.065f, 28.0f);

		L.DpadRadius = L.Unit * 0.155f;
		L.DpadCenter = FVector2D(MarginX + L.DpadRadius * 1.15f, Size.Y - MarginY - L.DpadRadius * 1.05f);

		L.ActionRadius = L.Unit * 0.082f;
		L.TurboRadius  = L.Unit * 0.062f;

		L.BtnACenter = FVector2D(Size.X - MarginX - L.ActionRadius * 1.05f, Size.Y - MarginY - L.ActionRadius * 1.45f);
		L.BtnBCenter = FVector2D(L.BtnACenter.X - L.ActionRadius * 2.30f,   Size.Y - MarginY - L.ActionRadius * 0.95f);
		L.BtnTurboCenter = FVector2D((L.BtnBCenter.X + L.BtnACenter.X) * 0.5f, L.BtnACenter.Y - L.ActionRadius * 2.15f);

		const float PillW = L.Unit * 0.145f;
		const float PillH = L.Unit * 0.062f;
		const float PillY = Size.Y - MarginY * 0.65f - PillH;
		const float Gap   = L.Unit * 0.035f;
		const float MidX  = Size.X * 0.5f;

		L.SelectRect = FBox2D(FVector2D(MidX - Gap * 0.5f - PillW, PillY), FVector2D(MidX - Gap * 0.5f, PillY + PillH));
		L.StartRect  = FBox2D(FVector2D(MidX + Gap * 0.5f, PillY),         FVector2D(MidX + Gap * 0.5f + PillW, PillY + PillH));
		return L;
	}

	bool IsNearAnyControl(const FVector2D& P) const
	{
		if (CachedSize.X < 64.0f || CachedSize.Y < 64.0f) return false;
		const FLayout L = ComputeLayout(CachedSize);
		if ((P - L.DpadCenter).Size() <= L.DpadRadius * 1.45f) return true;
		if ((P - L.BtnBCenter).Size() <= L.ActionRadius * 1.25f) return true;
		if ((P - L.BtnACenter).Size() <= L.ActionRadius * 1.25f) return true;
		if ((P - L.BtnTurboCenter).Size() <= L.TurboRadius * 1.28f) return true;
		if (L.SelectRect.IsInside(P) || L.StartRect.IsInside(P)) return true;
		return false;
	}

	mutable FVector2D CachedSize = FVector2D::ZeroVector;
	TMap<int32, FVector2D> ActiveTouches;
	bool bMouseDown = false;
};

void SFQOverlayWidget::Construct(const FArguments& InArgs)
{
	OnSettingsChanged = InArgs._OnSettingsChanged;
	OnHardReset       = InArgs._OnHardReset;
	OnCloseMenu       = InArgs._OnCloseMenu;
	OnToggleMenu      = InArgs._OnToggleMenu;

	const FSlateFontInfo HeaderFont = FCoreStyle::GetDefaultFontStyle("Bold", 13);
	const FSlateFontInfo LabelFont  = FCoreStyle::GetDefaultFontStyle("Regular", 11);
	const FSlateFontInfo NoteFont   = FCoreStyle::GetDefaultFontStyle("Regular", 10);

	auto MakeRow = [this, LabelFont](int32 RowIdx, const FString& Label, TSharedRef<SWidget> Control) -> TSharedRef<SWidget>
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(0.55f)
			.VAlign(VAlign_Center)
			.Padding(0.0f, 5.0f)
			[
				SNew(STextBlock)
				.Font(LabelFont)
				.Text_Lambda([this, RowIdx, Label]() { return GetRowLabelText(RowIdx, Label); })
				.ColorAndOpacity_Lambda([this, RowIdx]() { return GetRowLabelColor(RowIdx); })
			]
			+ SHorizontalBox::Slot()
			.FillWidth(0.45f)
			.VAlign(VAlign_Center)
			.Padding(10.0f, 5.0f, 0.0f, 5.0f)
			[
				Control
			];
	};

	VanillaHudBrush.DrawAs = ESlateBrushDrawType::Image;
	VanillaHudBrush.ImageSize = FVector2D(448.0f, 56.0f); // Pixel-exact 3.5x crisp NES scale of 128x16 vanilla HEALTH strip
	VanillaHudBrush.Tiling = ESlateBrushTileType::NoTile;

	ChildSlot
	[
		SNew(SOverlay)

		// 1. Ultrawide-Anchored Top-Left Vanilla NES HEALTH HUD (scalable via Settings.HudScale!)
		+ SOverlay::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		.Padding(28.0f, 22.0f)
		[
			SNew(SBox)
			.WidthOverride_Lambda([this]() { return 448.0f * FMath::Clamp(CachedSettings.HudScale, 0.5f, 3.0f); })
			.HeightOverride_Lambda([this]() { return 56.0f * FMath::Clamp(CachedSettings.HudScale, 0.5f, 3.0f); })
			.Visibility_Lambda([this]()
			{
				const bool bPlay = (GameMode == FQ_MODE_OVERWORLD || GameMode == FQ_MODE_SEWER);
				const bool bFaithful2D = (CachedSettings.VisualMode == EFQVisualMode::Classic2D) || (CachedSettings.CameraTiltDegrees <= 0.05f);
				const bool bUsingClassic4x3Framebuffer = !bPlay || (bFaithful2D && CachedSettings.AspectMode == EFQAspectMode::Classic4x3);
				return (!bUsingClassic4x3Framebuffer && VanillaHudBrush.GetResourceObject() != nullptr)
					? EVisibility::HitTestInvisible : EVisibility::Collapsed;
			})
			[
				SNew(SImage)
				.Image(&VanillaHudBrush)
			]
		]

		// 2. Toggleable Multi-Touch On-Screen NES Gamepad Overlay
		//    Placed BEFORE the Top-Right SETTINGS button so touch taps on SETTINGS are never blocked!
		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		[
			SAssignNew(TouchPadWidget, SFQTouchPadWidget)
			.Visibility_Lambda([this]()
			{
				return (CachedSettings.bShowTouchControls && !bShowMenu) ? EVisibility::Visible : EVisibility::Collapsed;
			})
		]

		// 2b. Subtle Top-Right Live Toast + SETTINGS Tap Button (always on top of touch pad!)
		+ SOverlay::Slot()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Top)
		.Padding(20.0f, 16.0f)
		[
			SNew(SDPIScaler)
			.DPIScale_Lambda([this]() { return ComputeChromeUiScale(); })
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 10.0f, 0.0f)
				[
					SNew(SBorder)
					.Visibility_Lambda([this]() { return ToastText.IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
					.BorderBackgroundColor(FLinearColor(0.05f, 0.06f, 0.12f, 0.78f))
					.Padding(FMargin(12.0f, 6.0f))
					[
						SNew(STextBlock)
						.Font(LabelFont)
						.Text_Lambda([this]() { return FText::FromString(ToastText); })
						.ColorAndOpacity(FLinearColor(0.82f, 0.92f, 1.0f))
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.TouchMethod(EButtonTouchMethod::Down)
					.ContentPadding(FMargin(14.0f, 8.0f))
					.Visibility_Lambda([this]()
					{
#if PLATFORM_ANDROID || PLATFORM_IOS
						return bShowMenu ? EVisibility::Collapsed : EVisibility::Visible;
#else
						return (CachedSettings.bShowTouchControls && !bShowMenu) ? EVisibility::Visible : EVisibility::Collapsed;
#endif
					})
					.ButtonColorAndOpacity(FLinearColor(0.10f, 0.14f, 0.24f, 0.78f))
					.OnClicked_Lambda([this]()
					{
						OnToggleMenu.ExecuteIfBound();
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Font(HeaderFont)
						.Text(FText::FromString(TEXT("SETTINGS")))
						.ColorAndOpacity(FLinearColor(0.96f, 0.88f, 0.50f))
					]
				]
			]
		]

		// 2c. Missing Core / ROM Error Banner (e.g., if Clean-Room Base APK was sideloaded directly)
		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SDPIScaler)
			.DPIScale_Lambda([this]() { return ComputeChromeUiScale(); })
			[
				SNew(SBorder)
				.Visibility_Lambda([this]() { return (!ErrorMessage.IsEmpty() && !bShowMenu) ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
				.BorderBackgroundColor(FLinearColor(0.18f, 0.05f, 0.06f, 0.94f))
				.Padding(FMargin(24.0f, 18.0f))
				[
					SNew(STextBlock)
					.Font(LabelFont)
					.Text_Lambda([this]() { return FText::FromString(ErrorMessage); })
					.ColorAndOpacity(FLinearColor(1.0f, 0.84f, 0.84f))
				]
			]
		]

		// 3. Full Interactive Settings Overlay (dynamically scaled to screen resolution via SDPIScaler!)
		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.Padding(FMargin(12.0f, 12.0f))
		[
			SNew(SDPIScaler)
			.DPIScale_Lambda([this]() { return ComputeMenuUiScale(); })
			[
				SNew(SBorder)
				.Visibility_Lambda([this]() { return bShowMenu ? EVisibility::Visible : EVisibility::Collapsed; })
				.BorderBackgroundColor(FLinearColor(0.04f, 0.05f, 0.09f, 0.95f))
				.Padding(FMargin(24.0f, 18.0f))
				[
					SNew(SBox)
					.MinDesiredWidth(580.0f)
					.MaxDesiredHeight_Lambda([this]()
					{
						const float Scale = FMath::Max(0.5f, ComputeMenuUiScale());
						return FMath::Max(320.0f, (CachedViewportLocalSize.Y * 0.88f) / Scale - 44.0f);
					})
					[
						SNew(SScrollBox)
						+ SScrollBox::Slot()
						[
							SNew(SVerticalBox)

							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(0.0f, 0.0f, 0.0f, 12.0f)
							[
								SNew(STextBlock)
								.Font(HeaderFont)
								.Text(FText::FromString(TEXT("FESTER'S QUEST — 2.5D RECOMPILATION SETTINGS")))
								.ColorAndOpacity(FLinearColor(0.96f, 0.86f, 0.45f))
							]

					// Row 0: Visual Mode
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(0, TEXT("Visual Mode (F2 / R5)"),
							SNew(SButton)
							.OnClicked_Lambda([this]() { SelectedRow = 0; ActivateRow(0, 1); return FReply::Handled(); })
							[ SNew(STextBlock).Text(this, &SFQOverlayWidget::GetVisualModeText) ])
					]

					// Row 1: Selectable 2.5D Camera Tilt Angle Slider (0..35 deg, subtle default 13.5 deg)
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(1, TEXT("2.5D Camera Tilt Angle ([ / ] / L5)"),
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
							[
								SNew(SSlider)
								.MinValue(0.0f)
								.MaxValue(35.0f)
								.Value_Lambda([this]() { return CachedSettings.CameraTiltDegrees; })
								.OnValueChanged_Lambda([this](float Val)
								{
									SelectedRow = 1;
									CachedSettings.CameraTiltDegrees = FMath::RoundToFloat(Val * 2.0f) * 0.5f;
									NotifyChanged();
								})
							]
							+ SHorizontalBox::Slot().AutoWidth().Padding(8.0f, 0.0f, 0.0f, 0.0f).VAlign(VAlign_Center)
							[
								SNew(STextBlock).Text(this, &SFQOverlayWidget::GetTiltValueText)
							])
					]

					// Row 2: Filter Preset
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(2, TEXT("Graphical Filter (F3 / R3)"),
							SNew(SButton)
							.OnClicked_Lambda([this]() { SelectedRow = 2; ActivateRow(2, 1); return FReply::Handled(); })
							[ SNew(STextBlock).Text(this, &SFQOverlayWidget::GetFilterText) ])
					]

					// Row 3: Aspect Ratio / Ultrawide
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(3, TEXT("Resolution / Ultrawide Aspect (F4)"),
							SNew(SButton)
							.OnClicked_Lambda([this]() { SelectedRow = 3; ActivateRow(3, 1); return FReply::Handled(); })
							[ SNew(STextBlock).Text(this, &SFQOverlayWidget::GetAspectText) ])
					]

					// Row 4: Health HUD Scale (2.5D / Wide Modes)
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(4, TEXT("Health HUD Scale (2.5D)"),
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
							[
								SNew(SSlider)
								.MinValue(0.5f)
								.MaxValue(3.0f)
								.Value_Lambda([this]() { return FMath::Clamp(CachedSettings.HudScale, 0.5f, 3.0f); })
								.OnValueChanged_Lambda([this](float Val)
								{
									SelectedRow = 4;
									CachedSettings.HudScale = FMath::RoundToFloat(Val * 4.0f) * 0.25f;
									NotifyChanged();
								})
							]
							+ SHorizontalBox::Slot().AutoWidth().Padding(8.0f, 0.0f, 0.0f, 0.0f).VAlign(VAlign_Center)
							[
								SNew(STextBlock).Text(this, &SFQOverlayWidget::GetHudScaleText)
							])
					]

					// Row 5: Fix Sprite Flicker Limit
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(5, TEXT("Fix NES 8-Sprite Flicker Limit"),
							SNew(SButton)
							.OnClicked_Lambda([this]() { SelectedRow = 5; ActivateRow(5, 1); return FReply::Handled(); })
							[ SNew(STextBlock).Text_Lambda([this]() { return GetBoolLabel(CachedSettings.bFixSpriteFlicker); }) ])
					]

					// Row 6: Optional Expanded Bullet/Enemy Culling
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(6, TEXT("Ultrawide Expanded Bullet/Enemy Culling"),
							SNew(SButton)
							.OnClicked_Lambda([this]() { SelectedRow = 6; ActivateRow(6, 1); return FReply::Handled(); })
							[ SNew(STextBlock).Text_Lambda([this]() { return GetBoolLabel(CachedSettings.bExpandedUltrawideCulling); }) ])
					]

					// Row 7: Turbo Fire Rate
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(7, TEXT("Turbo Fire Rate (Hold C/Y/RB/R4)"),
							SNew(SButton)
							.OnClicked_Lambda([this]() { SelectedRow = 7; ActivateRow(7, 1); return FReply::Handled(); })
							[ SNew(STextBlock).Text(this, &SFQOverlayWidget::GetTurboRateText) ])
					]

					// Row 8: Toggle Turbo B
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(8, TEXT("Turbo Toggle on Fire Button (F5 / L4)"),
							SNew(SButton)
							.OnClicked_Lambda([this]() { SelectedRow = 8; ActivateRow(8, 1); return FReply::Handled(); })
							[ SNew(STextBlock).Text_Lambda([this]() { return GetBoolLabel(CachedSettings.bTurboToggleB); }) ])
					]

					// Row 9: Steam Controller 2026 Gyro
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(9, TEXT("Steam Controller 2026 Gyro Look"),
							SNew(SButton)
							.OnClicked_Lambda([this]() { SelectedRow = 9; ActivateRow(9, 1); return FReply::Handled(); })
							[ SNew(STextBlock).Text_Lambda([this]() { return GetBoolLabel(CachedSettings.bEnableSteamControllerGyro); }) ])
					]

					// Row 10: HD Haptics
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(10, TEXT("Controller HD Haptics / Rumble"),
							SNew(SButton)
							.OnClicked_Lambda([this]() { SelectedRow = 10; ActivateRow(10, 1); return FReply::Handled(); })
							[ SNew(STextBlock).Text_Lambda([this]() { return GetBoolLabel(CachedSettings.bEnableHDHaptics); }) ])
					]

					// Row 11: On-Screen Touch Controls
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(11, TEXT("On-Screen Touch Controls"),
							SNew(SButton)
							.OnClicked_Lambda([this]() { SelectedRow = 11; ActivateRow(11, 1); return FReply::Handled(); })
							[ SNew(STextBlock).Text_Lambda([this]() { return GetBoolLabel(CachedSettings.bShowTouchControls); }) ])
					]

					// Live Controller & Controls Readout
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 10.0f, 0.0f, 4.0f)
					[
						SNew(STextBlock)
						.Font(NoteFont)
						.Text_Lambda([this]()
						{
							return FText::FromString(FString::Printf(TEXT("Controller: %s  |  No Save States (Authentic One-Life Run)"), *ControllerStatus));
						})
						.ColorAndOpacity(FLinearColor(0.68f, 0.80f, 0.95f))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 0.0f, 0.0f, 8.0f)
					[
						SNew(STextBlock)
						.Font(NoteFont)
						.Text(FText::FromString(TEXT("Controls: Pad A / Key X = Use Item  |  Pad X/B / Key Z = Shoot  |  Start / Enter = Inventory  |  D-Pad + A/Enter = Menu")))
						.ColorAndOpacity(FLinearColor(0.75f, 0.78f, 0.86f))
					]

					// Row 12 & 13: Footer Action Buttons
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 8.0f, 0.0f, 0.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 12.0f, 0.0f)
						[
							SNew(SButton)
							.ContentPadding(FMargin(16.0f, 8.0f))
							.OnClicked_Lambda([this]() { SelectedRow = 12; ActivateRow(12, 1); return FReply::Handled(); })
							[
								SNew(STextBlock)
								.Font(LabelFont)
								.Text_Lambda([this]() { return GetRowLabelText(12, TEXT("Resume Game")); })
								.ColorAndOpacity_Lambda([this]() { return GetRowLabelColor(12); })
							]
						]
						+ SHorizontalBox::Slot().AutoWidth()
						[
							SNew(SButton)
							.ContentPadding(FMargin(16.0f, 8.0f))
							.OnClicked_Lambda([this]() { SelectedRow = 13; ActivateRow(13, 1); return FReply::Handled(); })
							[
								SNew(STextBlock)
								.Font(LabelFont)
								.Text_Lambda([this]() { return GetRowLabelText(13, TEXT("Hard Reset Run (Ctrl+R)")); })
								.ColorAndOpacity_Lambda([this]() { return GetRowLabelColor(13); })
							]
						]
					]
					]
				]
			]
			]
		]
	];
}

void SFQOverlayWidget::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	const FVector2D Size = AllottedGeometry.GetLocalSize();
	if (Size.X >= 64.0f && Size.Y >= 64.0f)
	{
		CachedViewportLocalSize = Size;
	}
}

float SFQOverlayWidget::ComputeMenuUiScale() const
{
	const float W = FMath::Max(CachedViewportLocalSize.X, 320.0f);
	const float H = FMath::Max(CachedViewportLocalSize.Y, 240.0f);
#if PLATFORM_ANDROID || PLATFORM_IOS
	// Scale generously on Android phones/handhelds so every row & slider is comfortable to read and tap
	const float ScaleW = (W * 0.90f) / 630.0f;
	const float ScaleH = (H * 0.88f) / 560.0f;
	return FMath::Clamp(FMath::Min(ScaleW, ScaleH), 1.15f, 2.75f);
#else
	const float ScaleW = (W * 0.84f) / 630.0f;
	const float ScaleH = (H * 0.80f) / 560.0f;
	return FMath::Clamp(FMath::Min(ScaleW, ScaleH), 1.05f, 2.10f);
#endif
}

float SFQOverlayWidget::ComputeChromeUiScale() const
{
	const float H = FMath::Max(CachedViewportLocalSize.Y, 240.0f);
#if PLATFORM_ANDROID || PLATFORM_IOS
	return FMath::Clamp(H / 640.0f, 1.25f, 2.15f);
#else
	return FMath::Clamp(H / 960.0f, 1.00f, 1.50f);
#endif
}

void SFQOverlayWidget::UpdateLiveStatus(
	const FFQSettings& InSettings,
	int32 InHealthPips,
	uint8 InGameMode,
	bool bInShowSettingsMenu,
	const FString& InControllerStatus,
	const FString& InToastText,
	UTexture2D* InVanillaHudTexture,
	const FString& InErrorMessage)
{
	if ((bInShowSettingsMenu && !bShowMenu) || (!InSettings.bShowTouchControls && CachedSettings.bShowTouchControls))
	{
		if (TouchPadWidget.IsValid())
		{
			TouchPadWidget->ClearTouches();
		}
	}
	CachedSettings = InSettings;
	HealthPips = InHealthPips;
	GameMode = InGameMode;
	bShowMenu = bInShowSettingsMenu;
	ControllerStatus = InControllerStatus;
	ToastText = InToastText;
	ErrorMessage = InErrorMessage;
	if (InVanillaHudTexture && VanillaHudBrush.GetResourceObject() != InVanillaHudTexture)
	{
		VanillaHudBrush.SetResourceObject(InVanillaHudTexture);
	}
}

void SFQOverlayWidget::PollTouchInput(uint8& OutButtons, uint8& OutTurboMask) const
{
	OutButtons = 0;
	OutTurboMask = 0;
	if (!bShowMenu && CachedSettings.bShowTouchControls && TouchPadWidget.IsValid())
	{
		TouchPadWidget->PollInput(OutButtons, OutTurboMask);
	}
}

void SFQOverlayWidget::NotifyChanged()
{
	OnSettingsChanged.ExecuteIfBound(CachedSettings);
}

FSlateColor SFQOverlayWidget::GetRowLabelColor(int32 RowIndex) const
{
	return (RowIndex == SelectedRow)
		? FSlateColor(FLinearColor(1.0f, 0.88f, 0.38f))
		: FSlateColor(FLinearColor(0.88f, 0.90f, 0.96f));
}

FText SFQOverlayWidget::GetRowLabelText(int32 RowIndex, const FString& BaseLabel) const
{
	return FText::FromString(RowIndex == SelectedRow ? (TEXT("> ") + BaseLabel) : (TEXT("  ") + BaseLabel));
}

void SFQOverlayWidget::NavigateMenu(int32 DeltaRow, int32 DeltaAdjust, bool bActivate)
{
	if (!bShowMenu) return;

	if (DeltaRow != 0)
	{
		SelectedRow = ((SelectedRow + DeltaRow) % NumMenuRows + NumMenuRows) % NumMenuRows;
	}
	if (DeltaAdjust != 0 || bActivate)
	{
		const int32 Step = (DeltaAdjust != 0) ? DeltaAdjust : 1;
		if (bActivate || SelectedRow < 12)
		{
			ActivateRow(SelectedRow, Step);
		}
	}
}

void SFQOverlayWidget::ActivateRow(int32 RowIndex, int32 DeltaAdjust)
{
	const int32 Dir = (DeltaAdjust < 0) ? -1 : 1;
	switch (RowIndex)
	{
	case 0:
		CachedSettings.VisualMode = (CachedSettings.VisualMode == EFQVisualMode::OctopathHD2D)
			? EFQVisualMode::Classic2D : EFQVisualMode::OctopathHD2D;
		if (CachedSettings.VisualMode == EFQVisualMode::OctopathHD2D && CachedSettings.CameraTiltDegrees <= 0.05f)
		{
			CachedSettings.CameraTiltDegrees = 13.5f;
		}
		NotifyChanged();
		break;
	case 1:
		CachedSettings.CameraTiltDegrees = FMath::Clamp(CachedSettings.CameraTiltDegrees + Dir * 2.5f, 0.0f, 35.0f);
		NotifyChanged();
		break;
	case 2:
		CachedSettings.FilterPreset = static_cast<EFQFilterPreset>(((static_cast<int32>(CachedSettings.FilterPreset) + Dir) % 6 + 6) % 6);
		NotifyChanged();
		break;
	case 3:
		CachedSettings.AspectMode = static_cast<EFQAspectMode>(((static_cast<int32>(CachedSettings.AspectMode) + Dir) % 5 + 5) % 5);
		NotifyChanged();
		break;
	case 4:
		CachedSettings.HudScale = FMath::Clamp(FMath::RoundToFloat((CachedSettings.HudScale + Dir * 0.25f) * 4.0f) * 0.25f, 0.5f, 3.0f);
		NotifyChanged();
		break;
	case 5:
		CachedSettings.bFixSpriteFlicker = !CachedSettings.bFixSpriteFlicker;
		NotifyChanged();
		break;
	case 6:
		CachedSettings.bExpandedUltrawideCulling = !CachedSettings.bExpandedUltrawideCulling;
		NotifyChanged();
		break;
	case 7:
		CachedSettings.TurboRate = static_cast<EFQTurboRate>(((static_cast<int32>(CachedSettings.TurboRate) + Dir) % 5 + 5) % 5);
		NotifyChanged();
		break;
	case 8:
		CachedSettings.bTurboToggleB = !CachedSettings.bTurboToggleB;
		NotifyChanged();
		break;
	case 9:
		CachedSettings.bEnableSteamControllerGyro = !CachedSettings.bEnableSteamControllerGyro;
		NotifyChanged();
		break;
	case 10:
		CachedSettings.bEnableHDHaptics = !CachedSettings.bEnableHDHaptics;
		NotifyChanged();
		break;
	case 11:
		CachedSettings.bShowTouchControls = !CachedSettings.bShowTouchControls;
		NotifyChanged();
		break;
	case 12:
		OnCloseMenu.ExecuteIfBound();
		break;
	case 13:
		OnHardReset.ExecuteIfBound();
		break;
	default:
		break;
	}
}

FText SFQOverlayWidget::GetHudScaleText() const
{
	return FText::FromString(FString::Printf(TEXT("%.2fx"), FMath::Clamp(CachedSettings.HudScale, 0.5f, 3.0f)));
}

FText SFQOverlayWidget::GetTiltValueText() const
{
	if (CachedSettings.CameraTiltDegrees <= 0.05f)
	{
		return FText::FromString(TEXT("0.0 deg (Faithful 2D)"));
	}
	return FText::FromString(FString::Printf(TEXT("%.1f deg"), CachedSettings.CameraTiltDegrees));
}

FText SFQOverlayWidget::GetVisualModeText() const
{
	return FText::FromString(CachedSettings.VisualMode == EFQVisualMode::OctopathHD2D
		? TEXT("2.5D Mode") : TEXT("Faithful 2D (No 3D Effects)"));
}

FText SFQOverlayWidget::GetFilterText() const
{
	switch (CachedSettings.FilterPreset)
	{
	case EFQFilterPreset::CrispPixel:    return FText::FromString(TEXT("Crisp Pixel (Nearest)"));
	case EFQFilterPreset::CRTScanlines:  return FText::FromString(TEXT("CRT Scanlines"));
	case EFQFilterPreset::CRTShadowMask: return FText::FromString(TEXT("CRT Aperture Grille"));
	case EFQFilterPreset::ScaleFXSmooth: return FText::FromString(TEXT("ScaleFX Smooth (2x)"));
	case EFQFilterPreset::xBRZStyle:     return FText::FromString(TEXT("xBRZ Edge-Aware (2x)"));
	case EFQFilterPreset::WarmRetroCRT:  return FText::FromString(TEXT("Warm Retro CRT + Bloom"));
	default:                             return FText::FromString(TEXT("Crisp Pixel"));
	}
}

FText SFQOverlayWidget::GetAspectText() const
{
	switch (CachedSettings.AspectMode)
	{
	case EFQAspectMode::AutoUltrawide:      return FText::FromString(TEXT("Auto (Up to 32:9 Ultrawide)"));
	case EFQAspectMode::Classic4x3:         return FText::FromString(TEXT("Classic 4:3"));
	case EFQAspectMode::Widescreen16x9:     return FText::FromString(TEXT("Widescreen 16:9"));
	case EFQAspectMode::Ultrawide21x9:      return FText::FromString(TEXT("Ultrawide 21:9"));
	case EFQAspectMode::SuperUltrawide32x9: return FText::FromString(TEXT("Super Ultrawide 32:9"));
	default:                                return FText::FromString(TEXT("Auto"));
	}
}

FText SFQOverlayWidget::GetTurboRateText() const
{
	switch (CachedSettings.TurboRate)
	{
	case EFQTurboRate::Off:  return FText::FromString(TEXT("Off"));
	case EFQTurboRate::Hz10: return FText::FromString(TEXT("10 Hz"));
	case EFQTurboRate::Hz15: return FText::FromString(TEXT("15 Hz"));
	case EFQTurboRate::Hz20: return FText::FromString(TEXT("20 Hz"));
	case EFQTurboRate::Hz30: return FText::FromString(TEXT("30 Hz (Max NES)"));
	default:                 return FText::FromString(TEXT("30 Hz"));
	}
}

FText SFQOverlayWidget::GetBoolLabel(bool bVal) const
{
	return FText::FromString(bVal ? TEXT("ON") : TEXT("OFF"));
}
