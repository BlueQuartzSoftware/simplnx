# Split Data Array (By Tuple)

## Group (Subgroup)

Data Manipulation (Memory/Management)

## Description

This **Filter** splits a **Data Array** into several smaller arrays along a single tuple dimension. 
The user specifies how many tuples each output array should contain along that dimension; all other dimensions remain unchanged.

For example, given an array with tuple shape `(4, 3)`:

```
{0} {1} {2}
{3} {4} {5}
{6} {7} {8}
{9} {10} {11}
```

with tuples for the output arrays set to 2 & 1 and split dimension set to 1 produces two new arrays with tuple shapes (4,2) and (4,1) respectively:

```
{0} {1}
{3} {4}
{6} {7}
{9} {10}
```

```
{2}
{5}
{8}
{11}
```


### Output Container

The *Output Container* parameter controls where the resulting split arrays are placed:

- **New Data Group [0]**: Creates a new **DataGroup** to hold the split arrays.
- **Existing Data Group [1]**: Places the split arrays into an existing **DataGroup** selected by the user.
- **New Attribute Matrix [2]**: Creates a new **Attribute Matrix** to hold the split arrays.
- **Existing Attribute Matrix [3]**: Places the split arrays into an existing **Attribute Matrix** selected by the user.

An optional flag allows you to delete the original input array after splitting.

**Looking to split by _components_ instead?**  

See the *[Split Data Array (By Component)](SplitDataArrayByComponentFilter.md)* filter that separates each component into its own scalar array.

### Output size during preflight

When an earlier filter determines the input size during execution, choose *New Data Group* or *Existing Data Group* and enter *Split Dimension Counts*. Preflight can then list the output arrays. For example, counts of 2 and 3 create two paths. The selected input dimension must have length 5 when the filter runs.

The Attribute Matrix options calculate the number of output arrays from the input and destination dimensions. The selected dimension must contain at least one complete output block. Preflight stops if either shape is **Execution-dependent** because the set of output names is unknown.

### Tuple Counts

The per-output *tuple counts* are integers. The sum of all requested output counts along the split dimension must equal the input's tuple count along that dimension.

### Required Input Sources

- **Input Data Array** -- the array to split.

For **Attribute Matrix** output, a split dimension with zero extent causes an error.

### Dimension values

Explicit dimension-table values are dimensionless counts. Each value must be finite and whole, and must be less than 2^64.
Each shape product must fit the platform's unsigned size count. Preflight rejects an unrepresentable shape before conversion.
Each active split count and each new Attribute Matrix tuple dimension must be at least 1.
For a Data Group output, the sum of the split counts must fit the size count and equal the selected input extent.
For a new Attribute Matrix output, its shape product must fit the size count. Inactive tables are not validated.

% Auto generated parameter table will be inserted here

## Example Pipelines

## License & Copyright

Please see the description file distributed with this plugin.

## DREAM3D‑NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX‑Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D‑NX users can help answer your questions.