# Write LAMMPS File

## Group (Subgroup)

IO (Output)

## Description

This filter writes atom coordinates from a **Vertex Geometry** (a point cloud, where each point is one atom) into an input file for **LAMMPS**. LAMMPS (Large-scale Atomic/Molecular Massively Parallel Simulator) is an open-source molecular-dynamics code from Sandia National Laboratories that simulates the motion of atoms and molecules.

The typical workflow first builds an atomistic representation of a microstructure with the *Insert Atoms* filter. Given a microstructure, *Insert Atoms* follows the crystallographic orientation of each **Feature** (grain) to place atoms inside it and stores the resulting atom positions in a **Vertex Geometry**. This **Write LAMMPS File** filter then reads that **Vertex Geometry** and writes a LAMMPS data file that LAMMPS can use to initialize the atom coordinates of a simulation.

Atom coordinates are written in the physical units of the **Vertex Geometry** (the same units as the vertex positions, typically Angstroms or nanometers for atomistic data). Each value in *Atom Feature Labels* becomes the type of the corresponding atom. Labels must be positive integers. The largest label sets the number of atom types in the header. If the labels are grain IDs, each distinct grain ID is exported as a different atom type.

The writer preserves the stored Float32 coordinates when LAMMPS reads the text as double precision. Each lower box face is at the smallest atom coordinate on that axis. Each upper face is one representable double above the largest coordinate so that atoms on a fixed boundary import inside the box. This box encloses the atoms. A periodic crystal may require a different repeat distance. At execution the geometry must contain atoms and span a positive distance on every axis. The filter rejects a single atom or a flat axis and preserves any existing destination file.

### Example Output

Use the LAMMPS `atom_style atomic` command before `read_data`. Each row in the `Atoms` section gives the atom ID, atom type, and X, Y, and Z coordinates, followed by three zero image flags.

In this example the atoms occupy opposite corners of a unit cube. The written upper bounds keep the second atom inside all three fixed upper faces.

```text
LAMMPS data file

2 atoms

2 atom types

0 1.0000000000000002 xlo xhi
0 1.0000000000000002 ylo yhi
0 1.0000000000000002 zlo zhi

Atoms

1 1 0 0 0 0 0 0
2 2 1 1 1 0 0 0
```

### Required Input Sources

- **Vertex Geometry** -- the atom positions to export, typically produced by the *Insert Atoms* filter.
- **Atom Feature Labels** -- a per-atom integer array (one value per vertex) giving each atom's type, also produced by *Insert Atoms*.

% Auto generated parameter table will be inserted here

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
