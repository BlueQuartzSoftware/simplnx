# Compute Attribute Array Frequency Histogram (Feature)

## Description

This **Filter** accepts one or more numeric **DataArray** inputs and computes per-**Feature** histograms. A **Feature** is a connected region of **Cells** that share the same **Feature Id** (the integer label assigned by a segmentation filter). For each selected array, the per-Cell values are grouped according to their owning **Feature Id**, then divided into equal-width bins—using either automatically derived or user-defined minimum/maximum bounds—and counted per bin.

All **Input Data Arrays** must have one tuple per **Cell Feature Ids** entry. Preflight checks these counts first. When **Use Mask Array** is enabled, **Mask Array** must also have that count, even if the input selection is empty.

Outputs include:
- **Counts DataArray**: One N-component tuple per feature where N is the number of bins and each component holds the histogram count for that feature.
  - *Example*: With 5 bins, feature 8's counts appear as the five components at tuple index 8.
- **Bin Ranges DataArray**: One (N*2)-component tuple per feature defining each bin's inclusive lower bound and exclusive upper bound.
  - *Example*: For 4 bins spanning [0,8), a feature's tuple is [0,2), [2,4), [4,6), [6,8) represented as `[0,2,2,4,4,6,6,8]`.
- **Most Populated Bin DataArray**: One tuple per feature with two components. The first is the zero-based index of the most populated bin and the second is its count.
  - *Example*: If feature 3's third bin contains the most values, then the first component of tuple 3 is `2`.
- **Modal Bin Ranges INeighborList** (optional): Each feature has one list. Each modal entry is the stored lower/upper pair of the bin that counted a mode. A mode that falls outside the bins adds no pair. One pair is kept per mode, including duplicate pairs. For integer data, the stored bounds are rounded like Bin Ranges. For example, mode 3 can map to `{1,3}` when the bin width is 2.5. When the counting bin width has magnitude below `1E-10`, each populated feature instead gives one `{0, number of features}` pair.
  - *Example*: list 5 contains `[0.5, 10.2, 41.3, 54.1]` if feature 5 has two mode values and they fall between 0.5 and 10.2 and between 41.3 and 54.1.

### Output size during preflight

Preflight knows the number of bins. The row count of every histogram output, including the optional modal list, is **Execution-dependent**. Each nonnegative Feature Id indexes its own row. The highest ID determines the last row, so gaps in the IDs still occupy rows. If there are no nonnegative IDs, there are zero rows.

### Required Input Sources

- **Cell Feature Ids** -- the per-Cell **Feature** label array, typically produced by [Segment Features (Scalar)](ScalarSegmentFeaturesFilter.md) or another segmentation filter.

% Auto generated parameter table will be inserted here

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
