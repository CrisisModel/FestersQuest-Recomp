#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SCompoundWidget.h"
#include "Core/FQTypes.h"

class UTexture2D;

DECLARE_DELEGATE_OneParam(FFQOnSettingsChanged, const FFQSettings&);
DECLARE_DELEGATE(FFQOnHardReset);
DECLARE_DELEGATE(FFQOnCloseMenu);

/**
 * Ultrawide-anchored HUD (live Health pips in HD-2D mode + status banner)
 * and interactive In-Game Settings Menu (F1 / Esc / Controller Guide).
 * Explicitly omits any Save State UI to preserve authentic one-life run integrity.
 */
class FESTERSQUESTUE_API SFQOverlayWidget : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SFQOverlayWidget) {}
		SLATE_EVENT(FFQOnSettingsChanged, OnSettingsChanged)
		SLATE_EVENT(FFQOnHardReset, OnHardReset)
		SLATE_EVENT(FFQOnCloseMenu, OnCloseMenu)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	void UpdateLiveStatus(
		const FFQSettings& InSettings,
		int32 InHealthPips,
		uint8 InGameMode,
		bool bInShowSettingsMenu,
		const FString& InControllerStatus,
		const FString& InToastText,
		UTexture2D* InVanillaHudTexture = nullptr);

	/** Navigate and activate Settings Menu items via Gamepad/Steam Controller or Keyboard. */
	void NavigateMenu(int32 DeltaRow, int32 DeltaAdjust, bool bActivate);

private:
	static constexpr int32 NumMenuRows = 12;
	void ActivateRow(int32 RowIndex, int32 DeltaAdjust);
	FSlateColor GetRowLabelColor(int32 RowIndex) const;
	FText GetRowLabelText(int32 RowIndex, const FString& BaseLabel) const;

	FText GetTiltValueText() const;
	FText GetVisualModeText() const;
	FText GetFilterText() const;
	FText GetAspectText() const;
	FText GetTurboRateText() const;
	FText GetBoolLabel(bool bVal) const;
	void NotifyChanged();

	FFQOnSettingsChanged OnSettingsChanged;
	FFQOnHardReset OnHardReset;
	FFQOnCloseMenu OnCloseMenu;

	FFQSettings CachedSettings;
	int32 HealthPips = 0;
	uint8 GameMode = 0;
	bool bShowMenu = false;
	int32 SelectedRow = 0;
	FString ControllerStatus;
	FString ToastText;
	FSlateBrush VanillaHudBrush;
};
