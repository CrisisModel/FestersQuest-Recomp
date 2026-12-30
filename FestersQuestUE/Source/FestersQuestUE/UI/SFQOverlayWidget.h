#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SCompoundWidget.h"
#include "Core/FQTypes.h"

class UTexture2D;

DECLARE_DELEGATE_OneParam(FFQOnSettingsChanged, const FFQSettings&);
DECLARE_DELEGATE(FFQOnHardReset);
DECLARE_DELEGATE(FFQOnCloseMenu);
DECLARE_DELEGATE(FFQOnToggleMenu);

class SFQTouchPadWidget;

/**
 * Ultrawide-anchored HUD (live Health pips in 2.5D mode + status banner),
 * toggleable multi-touch on-screen NES gamepad overlay,
 * and interactive In-Game Settings Menu (F1 / Esc / Controller Guide / Touch Menu).
 * Explicitly omits any Save State UI to preserve authentic one-life run integrity.
 */
class FESTERSQUESTUE_API SFQOverlayWidget : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SFQOverlayWidget) {}
		SLATE_EVENT(FFQOnSettingsChanged, OnSettingsChanged)
		SLATE_EVENT(FFQOnHardReset, OnHardReset)
		SLATE_EVENT(FFQOnCloseMenu, OnCloseMenu)
		SLATE_EVENT(FFQOnToggleMenu, OnToggleMenu)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	void UpdateLiveStatus(
		const FFQSettings& InSettings,
		int32 InHealthPips,
		uint8 InGameMode,
		bool bInShowSettingsMenu,
		const FString& InControllerStatus,
		const FString& InToastText,
		UTexture2D* InVanillaHudTexture = nullptr,
		const FString& InErrorMessage = FString());

	/** Polls currently held virtual multi-touch gamepad buttons (0 when touch overlay is off or menu is open). */
	void PollTouchInput(uint8& OutButtons, uint8& OutTurboMask) const;

	/** Navigate and activate Settings Menu items via Gamepad/Steam Controller or Keyboard. */
	void NavigateMenu(int32 DeltaRow, int32 DeltaAdjust, bool bActivate);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	static constexpr int32 NumMenuRows = 14;
	void ActivateRow(int32 RowIndex, int32 DeltaAdjust);
	float ComputeMenuUiScale() const;
	float ComputeChromeUiScale() const;
	FSlateColor GetRowLabelColor(int32 RowIndex) const;
	FText GetRowLabelText(int32 RowIndex, const FString& BaseLabel) const;

	FText GetTiltValueText() const;
	FText GetHudScaleText() const;
	FText GetVisualModeText() const;
	FText GetFilterText() const;
	FText GetAspectText() const;
	FText GetTurboRateText() const;
	FText GetBoolLabel(bool bVal) const;
	void NotifyChanged();

	FFQOnSettingsChanged OnSettingsChanged;
	FFQOnHardReset OnHardReset;
	FFQOnCloseMenu OnCloseMenu;
	FFQOnToggleMenu OnToggleMenu;

	TSharedPtr<SFQTouchPadWidget> TouchPadWidget;

	FFQSettings CachedSettings;
	int32 HealthPips = 0;
	uint8 GameMode = 0;
	bool bShowMenu = false;
	int32 SelectedRow = 0;
	FString ControllerStatus;
	FString ToastText;
	FString ErrorMessage;
	FSlateBrush VanillaHudBrush;
	FVector2D CachedViewportLocalSize = FVector2D(1280.0f, 720.0f);
};
