# ufmf background histogram

`BackgroundData_ufmf` (`src/gui/background_data_ufmf.cpp`) holds the per-pixel histogram from which the ufmf writer computes the median background image.

## Layout

- `binPtr_` (256 bins, `DEFAULT_NUM_BINS` in `background_histogram_ufmf.cpp`): `unsigned int[numPixels * numBins]`, index `pixel + numPixels*bin`, with `pixel = col + numCols*row`.
- `cntPtr_`: `unsigned long[numPixels]`, the number of samples per pixel.

## Change

Sizes and indices were computed in 32-bit `unsigned int`. For large images `rows*cols*bins` overflows (4504 × 4504 × 256 is about 5.2 × 10^9), so the buffer was too small and the code wrote outside it. Now all sizes and indices are `size_t`.

Two smaller fixes in the same file:

- `addImage()` clamps the bin to `numBins_ - 1`, in case `pix/binSize_` is out of range.
- `getMedianImage()`: the loop condition `bin<numBins_, cntCurrent<=cntHalf` used the comma operator, so the bin limit was ignored. It is now `&&`. `binValue` is initialised.

## Pitfall

The buffer is still width × height × bins × 4 bytes (about 20.8 GB for 4504 × 4504 with 256 bins). The fix makes the indexing correct; it does not reduce memory use. If the allocation fails, `new` throws.
