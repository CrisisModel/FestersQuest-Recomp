#include "UI/SFQOverlayWidget.h"
#include "fq_core.h"
#include "Engine/Texture2D.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

void SFQOverlayWidget::Construct(const FArguments& InArgs)
{
	OnSettingsChanged = InArgs._OnSettingsChanged;
	OnHardReset       = InArgs._OnHardReset;
	OnCloseMenu       = InArgs._OnCloseMenu;

	auto MakeRow = [this](int32 RowIdx, const FString& Label, TSharedRef<SWidget> Control) -> TSharedRef<SWidget>
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(0.55f)
			.VAlign(VAlign_Center)
			.Padding(0.0f, 4.0f)
			[
				SNew(STextBlock)
				.Text_Lambda([this, RowIdx, Label]() { return GetRowLabelText(RowIdx, Label); })
				.ColorAndOpacity_Lambda([this, RowIdx]() { return GetRowLabelColor(RowIdx); })
			]
			+ SHorizontalBox::Slot()
			.FillWidth(0.45f)
			.VAlign(VAlign_Center)
			.Padding(8.0f, 4.0f, 0.0f, 4.0f)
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

		// 1. Ultrawide-Anchored Top-Left Vanilla NES HEALTH HUD (pixel-exact live CHR sprites, no fake text/box!)
		+ SOverlay::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		.Padding(28.0f, 22.0f)
		[
			SNew(SImage)
			.Image(&VanillaHudBrush)
			.Visibility_Lambda([this]()
			{
				const bool bPlay = (GameMode == FQ_MODE_OVERWORLD || GameMode == FQ_MODE_SEWER);
				const bool bFaithful2D = (CachedSettings.VisualMode == EFQVisualMode::Classic2D) || (CachedSettings.CameraTiltDegrees <= 0.05f);
				const bool bUsingClassic4x3Framebuffer = !bPlay || (bFaithful2D && CachedSettings.AspectMode == EFQAspectMode::Classic4x3);
				return (!bUsingClassic4x3Framebuffer && VanillaHudBrush.GetResourceObject() != nullptr)
					? EVisibility::HitTestInvisible : EVisibility::Collapsed;
			})
		]

		// 2. Subtle Top-Right Live Toast / Shortcut Hint
		+ SOverlay::Slot()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Top)
		.Padding(24.0f, 20.0f)
		[
			SNew(SBorder)
			.Visibility_Lambda([this]() { return ToastText.IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
			.BorderBackgroundColor(FLinearColor(0.05f, 0.06f, 0.12f, 0.78f))
			.Padding(FMargin(12.0f, 6.0f))
			[
				SNew(STextBlock)
				.Text_Lambda([this]() { return FText::FromString(ToastText); })
				.ColorAndOpacity(FLinearColor(0.82f, 0.92f, 1.0f))
			]
		]

		// 3. Full Interactive Settings Overlay (F1 / Esc / Guide)
		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SBorder)
			.Visibility_Lambda([this]() { return bShowMenu ? EVisibility::Visible : EVisibility::Collapsed; })
			.BorderBackgroundColor(FLinearColor(0.04f, 0.05f, 0.09f, 0.94f))
			.Padding(FMargin(28.0f, 22.0f))
			[
				SNew(SBox)
				.MinDesiredWidth(560.0f)
				[
					SNew(SVerticalBox)

					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 0.0f, 0.0f, 12.0f)
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("FESTER'S QUEST — HD-2D RECOMPILATION SETTINGS (F1 / ESC)")))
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

					// Row 1: Selectable Octopath Camera Tilt Angle Slider (0..35 deg, subtle default 13.5 deg)
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(1, TEXT("HD-2D Camera Tilt Angle ([ / ] / L5)"),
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

					// Row 4: Fix Sprite Flicker Limit
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(4, TEXT("Fix NES 8-Sprite Flicker Limit"),
							SNew(SButton)
							.OnClicked_Lambda([this]() { SelectedRow = 4; ActivateRow(4, 1); return FReply::Handled(); })
							[ SNew(STextBlock).Text_Lambda([this]() { return GetBoolLabel(CachedSettings.bFixSpriteFlicker); }) ])
					]

					// Row 5: Optional Expanded Bullet/Enemy Culling
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(5, TEXT("Ultrawide Expanded Bullet/Enemy Culling"),
							SNew(SButton)
							.OnClicked_Lambda([this]() { SelectedRow = 5; ActivateRow(5, 1); return FReply::Handled(); })
							[ SNew(STextBlock).Text_Lambda([this]() { return GetBoolLabel(CachedSettings.bExpandedUltrawideCulling); }) ])
					]

					// Row 6: Turbo Fire Rate
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(6, TEXT("Turbo Fire Rate (Hold C/Y/RB/R4)"),
							SNew(SButton)
							.OnClicked_Lambda([this]() { SelectedRow = 6; ActivateRow(6, 1); return FReply::Handled(); })
							[ SNew(STextBlock).Text(this, &SFQOverlayWidget::GetTurboRateText) ])
					]

					// Row 7: Toggle Turbo B
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(7, TEXT("Turbo Toggle on Fire Button (F5 / L4)"),
							SNew(SButton)
							.OnClicked_Lambda([this]() { SelectedRow = 7; ActivateRow(7, 1); return FReply::Handled(); })
							[ SNew(STextBlock).Text_Lambda([this]() { return GetBoolLabel(CachedSettings.bTurboToggleB); }) ])
					]

					// Row 8: Steam Controller 2026 Gyro
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(8, TEXT("Steam Controller 2026 Gyro Look"),
							SNew(SButton)
							.OnClicked_Lambda([this]() { SelectedRow = 8; ActivateRow(8, 1); return FReply::Handled(); })
							[ SNew(STextBlock).Text_Lambda([this]() { return GetBoolLabel(CachedSettings.bEnableSteamControllerGyro); }) ])
					]

					// Row 9: HD Haptics
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(9, TEXT("Controller HD Haptics / Rumble"),
							SNew(SButton)
							.OnClicked_Lambda([this]() { SelectedRow = 9; ActivateRow(9, 1); return FReply::Handled(); })
							[ SNew(STextBlock).Text_Lambda([this]() { return GetBoolLabel(CachedSettings.bEnableHDHaptics); }) ])
					]

					// Live Controller & Controls Readout
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 10.0f, 0.0f, 4.0f)
					[
						SNew(STextBlock)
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
						.Text(FText::FromString(TEXT("Controls: Pad A / Key X = Use Item  |  Pad X/B / Key Z = Shoot  |  Start / Enter = Inventory  |  D-Pad + A/Enter = Menu")))
						.ColorAndOpacity(FLinearColor(0.75f, 0.78f, 0.86f))
					]

					// Row 10 & 11: Footer Action Buttons
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 6.0f, 0.0f, 0.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 12.0f, 0.0f)
						[
							SNew(SButton)
							.OnClicked_Lambda([this]() { SelectedRow = 10; ActivateRow(10, 1); return FReply::Handled(); })
							[
								SNew(STextBlock)
								.Text_Lambda([this]() { return GetRowLabelText(10, TEXT("Resume Game")); })
								.ColorAndOpacity_Lambda([this]() { return GetRowLabelColor(10); })
							]
						]
						+ SHorizontalBox::Slot().AutoWidth()
						[
							SNew(SButton)
							.OnClicked_Lambda([this]() { SelectedRow = 11; ActivateRow(11, 1); return FReply::Handled(); })
							[
								SNew(STextBlock)
								.Text_Lambda([this]() { return GetRowLabelText(11, TEXT("Hard Reset Run (Ctrl+R)")); })
								.ColorAndOpacity_Lambda([this]() { return GetRowLabelColor(11); })
							]
						]
					]
				]
			]
		]
	];
}

void SFQOverlayWidget::UpdateLiveStatus(
	const FFQSettings& InSettings,
	int32 InHealthPips,
	uint8 InGameMode,
	bool bInShowSettingsMenu,
	const FString& InControllerStatus,
	const FString& InToastText,
	UTexture2D* InVanillaHudTexture)
{
	CachedSettings = InSettings;
	HealthPips = InHealthPips;
	GameMode = InGameMode;
	bShowMenu = bInShowSettingsMenu;
	ControllerStatus = InControllerStatus;
	ToastText = InToastText;
	if (InVanillaHudTexture && VanillaHudBrush.GetResourceObject() != InVanillaHudTexture)
	{
		VanillaHudBrush.SetResourceObject(InVanillaHudTexture);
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
		if (bActivate || SelectedRow < 10)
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
		CachedSettings.bFixSpriteFlicker = !CachedSettings.bFixSpriteFlicker;
		NotifyChanged();
		break;
	case 5:
		CachedSettings.bExpandedUltrawideCulling = !CachedSettings.bExpandedUltrawideCulling;
		NotifyChanged();
		break;
	case 6:
		CachedSettings.TurboRate = static_cast<EFQTurboRate>(((static_cast<int32>(CachedSettings.TurboRate) + Dir) % 5 + 5) % 5);
		NotifyChanged();
		break;
	case 7:
		CachedSettings.bTurboToggleB = !CachedSettings.bTurboToggleB;
		NotifyChanged();
		break;
	case 8:
		CachedSettings.bEnableSteamControllerGyro = !CachedSettings.bEnableSteamControllerGyro;
		NotifyChanged();
		break;
	case 9:
		CachedSettings.bEnableHDHaptics = !CachedSettings.bEnableHDHaptics;
		NotifyChanged();
		break;
	case 10:
		OnCloseMenu.ExecuteIfBound();
		break;
	case 11:
		OnHardReset.ExecuteIfBound();
		break;
	default:
		break;
	}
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
		? TEXT("Octopath HD-2D (2.5D)") : TEXT("Faithful 2D (No 3D Effects)"));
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
