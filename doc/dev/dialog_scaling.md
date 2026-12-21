# Dialog sizes and display scaling

The settings dialogs had fixed `maximumSize` values in pixels in their `.ui` files. With Windows display scaling above 100 % the fonts grow but the widgets did not, so text overlapped or was cut off.

## Change

- `src/gui/alignment_settings_dialog.ui`, `format7_settings_dialog.ui`, `logging_settings_dialog.ui`, `property_dialog.ui`, `timer_settings_dialog.ui`: the `maximumSize` properties on the dialogs and their widgets are removed. Minimum sizes stay, so the layouts can grow but not shrink below the old size.
- `src/gui/auto_naming_dialog.ui`: the fixed minimum and maximum size (380 × 220) is replaced by `QLayout::SetFixedSize` on the top layout, so the dialog takes the size its contents need.

## Rule for new dialogs

Do not set pixel maximum sizes in Qt Designer. Let the layout decide, and use `SetFixedSize` on the top layout if a dialog must not be resized.

## Testing

Set Windows display scaling to 150 % or more, start BIAS and open each settings dialog. All labels and fields must be readable.
