# Attribute Array Calculator

## Group (Subgroup)

Core (Generation)

## Description

**Attribute Array Calculator** evaluates a mathematical expression and stores the result in a new **Attribute Array**. Use parentheses to change the order of operations.

## Usage & Syntax

Enter numbers, operators and array names in **Infix Expression**. Select the **Attribute Matrix** that contains the input arrays. For an expression such as `A + B`, the calculator combines corresponding values in each tuple. The arrays must have matching tuple counts and component shapes.

### Choosing the output type

The calculator uses Float64 for all calculations. **Output Numeric Type** controls how it stores the final result. The default is Float64. Integers with a magnitude above 2⁵³ can lose precision during calculation, even if you select Int64 or UInt64 for the output.

For integer output, the calculator removes the fractional part toward zero. If the resulting integer is outside the selected range, the calculator **clips** it to the nearest limit. One warning reports the number of clipped output values across all tuples and components.

| Calculated value | UInt8 output | Counts as clipped |
| --- | --- | --- |
| −3.5 | 0 | Yes |
| −0.5 | 0 | No |
| 255.9 | 255 | No |
| 300 | 255 | Yes |

Choose a type with a wider range to avoid clipping. Choose a floating-point type to retain fractions.

An expression such as `sqrt(-1)` can produce NaN, and `1 / 0` can produce infinity. Floating-point output preserves these results. For integer output, the filter stops with an error that identifies the output array, type and first invalid value by its zero-based index. The index counts individual components across tuples. For example, index 5 in a three-component array means tuple 1, component 2. Correct the expression or select a floating-point type and run the filter again. Do not use partial output from a failed calculation.

### Expressions Without Arrays

The calculator evaluates a scalar expression such as `6 / 3` once. If the output is in an **Attribute Matrix**, each tuple receives the same value. A clipped scalar repeated across ten tuples counts as ten clipped values. Outside an Attribute Matrix, a scalar result has one tuple and one component.

### Operators

There are several mathematical operators available for usage in an infix expression. Operators may either be *binary* (requiring two items to operate) or *unary* (requiring only one item to operate). Some unary operators may also require more than one argument.  The tables below list the available mathematical operators.

#### Binary Operators

| Symbol | Name | Operation |
|-----------|----------|---------------|
| `+` | addition | Adds two items |
| `-` | subtraction | Subtracts two items |
| `*` | multiplication | Multiplies two items |
| `/` | division | Divides two items |
| x^y | exponentiation | Raises the base *x* to the *y* power |

#### Unary Operators

| Symbol | Name | Number of Arguments | Operation |
|-----------|----------|-------------------------------|---------------|
| e^y | exponential function | 1 | Raises *e* to the *y* power |
| sin(x) | sine function | 1 | Computes the sine of *x* |
| cos(x) | cosine function | 1 | Computes the cosine of *x* |
| tan(x) | tangent function | 1 | Computes the tangent of *x* |
| asin(x) | arcsine function | 1 | Computes the arcsine of *x* |
| acos(x) | arccosine function | 1 | Computes the arccosine of *x* |
| atan(x) | arctangent function | 1 | Computes the arctangent of *x* |
| abs(x) | absolute value | 1 | Returns the absolute value of *x* |
| ceil(x) | ceiling function | 1 | Returns the smallest integral value not less than *x* |
| floor(x) | floor function | 1 | Returns the largest integral value not greater than *x* |
| log10(x) | base 10 logarithm | 1 | Computes the base 10 logarithm of *x* |
| ln(x) | natural logarithm | 1 | Computes the natural logarithm of *x* |
| sqrt(x) | square root | 1 | Computes the square root of *x* |
| log(b, x) | base *b* logarithm | 2 | Computes the base *b* logarithm of *x* |
| root(r, ind) | *ind<sup>th</sup>* root | 2 | Computes the *ind<sup>th</sup>* root of the radicand*r* |

#### Trigonometric Operators and Degrees/Radians

The direct trigonometric operators (**sin**, **cos** and **tan**) can operate on either radians or degrees, which can be selected by the user from the **Filter** interface.  Similarly, the inverse trigonometric operators (**asin**, **acos** and **atan**) will return either radians or degrees depending on the selection in the **Filter** interface. Note that by default, DREAM3D-NX **Filters** generally assume angle values are in radians. The Convert Angles to Degrees or Radians can be used to convert arrays from radians to degrees and vice versa.

### Output size during preflight

An expression that produces a scalar fills the selected Attribute Matrix. A one-tuple array remains an array. To repeat its value, select a tuple and component. For example, `(A + 1)[0, 0] + B` uses one value from the expression in parentheses and keeps the shape of *B*. If a tuple count is **Execution-dependent**, preflight still checks component indices and every known tuple bound. An empty array has no tuple at index 0.

### Using Arrays in Expressions

Any **Attribute Array** available in the selected **Attribute Matrix** is eligible to be used in the infix expression and multiple arrays may be used in the same expression, but all arrays in any given expression must have the same number of components.  Arrays may be entered into the infix expression by typing their exact name, or by using the dropdown menus in the interface labeled *Scalars* (for single component arrays) or *Vectors* (for multi-component arrays). Operations on arrays are computed tuple-by-tuple. For example, consider a single component **Attribute Array** named *Foo* that has five tuples, with the values stored being the first 5 prime numbers. The array *Foo* then looks as follows:

    [2, 3, 5, 7, 11]

If the user enters the infix expression `Foo + 3`, the result of the **Filter** is a new array with exactly five tuples that contains the values:

    [5, 6, 8, 10, 14]

Now consider another single component array named *Bar* that has the value 4.25 at all tuples.  If the infix expression `(Foo + Bar) * 4` is entered, then the output values are as follows:

    [25, 29, 37, 45, 61]

If there is a third available array named *Baz* that has three components, it cannot be used in infix expressions with *Foo* or *Bar*. For example, the infix expression `Foo + Baz` is not valid, and a parsing error will be presented.

#### Using Multi-Component Arrays

There are two ways to enter multi-component arrays into the infix expression.  Arrays may be entered without an index for a component. In this case, operations are performed both tuple-by-tuple *and* component-by-component, and the output array will have the same number of components as the input arrays. For example, consider two arrays *Foo* and *Bar* that are each 3-component arrays with two tuples whose values are as follows:

    Foo: [{1, 2, 3}, {4, 5, 6}]
    Bar: [{-1, -2, -3}, {-4, -5, -6}]

If the infix expression `Foo + Bar` then the output values are as follows:

    [{0, 0, 0}, {0, 0, 0}]

Alternatively, multi-component arrays may be entered specifying a particular *index*. In this case, operations are performed tuple-by-tuple, but only for the specific component specified in each array, so the output array will always be a scalar value. Indices use `[c]` for a component or `[t, c]` for a tuple and component. Either form can follow an array name, a function call, or a parenthesized expression. For example, `max("MC1","MC2")[1]` selects component 1 of the function result. Additionally, indices are *zero based*.  For example, `Foo[1]` is valid syntax, but `Foo[3]` is not valid. Additionally, indices must be positive integers only.  If any array in the infix expression uses index notation, then all arrays must specify an index.

Consider the infix expression `Foo[0] + Foo[1] + Foo[2]`. This expression will add all the components of *Foo* for each tuple. The result of this expression is the following:

    [6, 15]

The infix expression `Foo[0] * Bar[2]` multiplies the first component of *Foo* with the third component of *Bar* for each tuple.  The result if this expression is as follows:

    [-3, -24]

#### Explicit Array Names

It is possible to force the **Filter** to treat a term in the infix expression as the literal name of an **Attribute Array**.  To force an item to be considered an array name literal, surround it in double quotes. Forcing literal names in this fashion allows for arrays to take the same name as mathematical operators. Consider the following examples:

1. If there is an array named "+", the user can create a valid equation such as `3 + "+"`.  This equation adds three to every element in the "+" array.

2. For an array names "452", the user can create a valid equation such as `6 * "452"`.  This equation multiplies every element in the "452" array by 6.

3. For array names "-" and "4" with 3 components each, the user can create a valid equation such as `"-"[2] + "4"[0]`.  This equation adds the third component in array "-" to the first component in array "4" for each tuple.

In most cases, attempting to write equations like these without putting the double quotes around the desired array name will cause an error due to ambiguity.

## Examples

    Confidence Index + 3 / ln(4*Fit)

This equation multiplies every tuple in the *Fit* array by *4* and then finds the *natural logarithm* of those results.  Then, it divides *3* by those values and *adds* the results of that to every element in the *Confidence Index* array.

    Array1[0] - Array2[1]

This equation subtracts the second component in *Array2* from the first component in *Array1* for each tuple. The resulting array will have the same number of tuples as *Array1* and *Array2*, but only one component.

    Array1 + Array2

This equation adds every element in *Array2* with every element in *Array1*.  The resulting array will have the same number of tuples and components as *Array1* and *Array2*.

    6 / 3

This equation returns the scalar value *2*.

    root(8, 3)

This equation returns the cube root of *8*, which is *2*.

    3 ^ Array1

This equation raises *3* to the power of the value stored in every component of every tuple in *Array1*.  The resulting array has the same tuple and component size of *Array1*.

### Required Input Sources

Select existing arrays from the source Attribute Matrix. If you store an array result in another Attribute Matrix, its tuple count must match the result.

## Algorithm

For both in-memory and disk-backed arrays, the calculator reads and evaluates groups of tuples and writes each group together. This limits temporary storage to the values needed for the current group and expression. If an integer conversion fails, the filter skips the write for that group. Earlier groups can remain in the output.

% Auto generated parameter table will be inserted here

## Example Pipelines

+ `ArrayCalculatorExample.d3dpipeline`

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
