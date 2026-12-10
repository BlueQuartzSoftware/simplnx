import unittest

import simplnx as nx


class GeometryUnitsTest(unittest.TestCase):
    def apply_action(self, data_structure, action):
        result = action.apply(data_structure, nx.IDataAction.Mode.Execute)
        self.assertTrue(result.valid(), [str(error) for error in result.errors])

    def test_image_geometry_action_requires_units(self):
        path = nx.DataPath(["Image"])
        with self.assertRaises(TypeError):
            nx.CreateImageGeometryAction(path, [2, 3, 4], [0.0] * 3, [1.0] * 3, "Cell Data")

    def test_image_geometry_action_applies_units(self):
        path = nx.DataPath(["Image"])
        for unit in (nx.IGeometry.LengthUnit.Millimeter, nx.IGeometry.LengthUnit.Unspecified):
            with self.subTest(unit=unit):
                data_structure = nx.DataStructure()
                action = nx.CreateImageGeometryAction(path, [2, 3, 4], [0.0] * 3, [1.0] * 3, "Cell Data", units=unit)
                self.apply_action(data_structure, action)
                self.assertEqual(data_structure[path].units, unit)

    def test_setting_units_preserves_image_origin_and_spacing(self):
        data_structure = nx.DataStructure()
        path = nx.DataPath(["Image"])
        origin = (4.0, -2.0, 8.0)
        spacing = (0.25, 0.5, 1.0)
        self.apply_action(data_structure, nx.CreateImageGeometryAction(path, [2, 3, 4], origin, spacing, "Cell Data", nx.IGeometry.LengthUnit.Micrometer))

        data_structure[path].units = nx.IGeometry.LengthUnit.Millimeter
        geometry = data_structure[path]
        self.assertEqual(geometry.units, nx.IGeometry.LengthUnit.Millimeter)
        self.assertEqual(geometry.origin, origin)
        self.assertEqual(geometry.spacing, spacing)

    def test_vertex_geometry_actions_accept_units_and_default_to_meter(self):
        data_structure = nx.DataStructure()
        coords_path = nx.DataPath(["Coordinates"])
        self.apply_action(data_structure, nx.CreateArrayAction(nx.DataType.float32, [2], [3], coords_path))

        for name, arguments in (
            ("Allocate", (2, "Vertex Data", "Vertices")),
            ("Copy", (coords_path, "Vertex Data", nx.ArrayHandlingType.Copy)),
        ):
            with self.subTest(constructor=name):
                default_path = nx.DataPath([name + "Default"])
                self.apply_action(data_structure, nx.CreateVertexGeometryAction(default_path, *arguments))
                self.assertEqual(data_structure[default_path].units, nx.IGeometry.LengthUnit.Meter)

                explicit_path = nx.DataPath([name + "Explicit"])
                self.apply_action(data_structure, nx.CreateVertexGeometryAction(explicit_path, *arguments, units=nx.IGeometry.LengthUnit.Unspecified))
                self.assertEqual(data_structure[explicit_path].units, nx.IGeometry.LengthUnit.Unspecified)


if __name__ == "__main__":
    unittest.main()
