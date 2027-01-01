# Copy Data Object

## Group (Subgroup)

Core (Generation)

## Description

This filter creates independent copies of the selected **Data Objects**. Copying a group also copies all its descendants.

During preflight, each array copy has the same type and dimensions as the original. The filter reads and copies the array values only during execution. Editing a copy does not change the original.

**Copied Object(s) Suffix** applies only to the selected objects. For example, if you select *A* and use the suffix `_copy`, the path `A/A child/x` becomes `A_copy/A child/x`.

### Output size during preflight

When copying an array to an Attribute Matrix, preflight can show the destination path while either tuple count is **Execution-dependent**. A copy keeps the source component dimensions. The final tuple count must agree with the destination matrix.

### Required Input Sources

Select one or more existing objects under **Objects to copy**. By default, the copies stay under the same parent and require a nonempty suffix.

Enable **Copy to New Parent** to place the copies in an existing group. Select that group under **New Parent Destination**. If you select an **Attribute Matrix**, the arrays must match its tuple dimensions.

% Auto generated parameter table will be inserted here

## Example Pipelines

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
