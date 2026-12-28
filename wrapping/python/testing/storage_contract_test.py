import importlib.util
import tempfile
import unittest
from pathlib import Path

import numpy as np

import simplnx as nx


MAX_TUPLE_COUNT = int(np.iinfo(np.intp).max)
RESIZE_ERROR_CODE = "-6035"


def data_path(*names):
    return nx.DataPath(list(names))


class StorageContractTest(unittest.TestCase):
    def apply_action(self, action, data_structure):
        result = action.apply(data_structure, nx.IDataAction.Mode.Execute)
        self.assertTrue(result.valid(), [str(error) for error in result.errors])

    def assert_resize_error(self, operation):
        with self.assertRaises(RuntimeError) as context:
            operation()
        message = str(context.exception)
        self.assertIn(RESIZE_ERROR_CODE, message)
        return message

    def test_import_h5_object_paths_action_accepts_default_geometry_option(self):
        image = data_path("Image")
        source = nx.DataStructure()
        result = nx.create_image_geometry(source, image, (1, 1, 1), (2.0, 3.0, 4.0), (1.0, 2.0, 3.0))
        self.assertTrue(result.valid(), result.errors)
        with tempfile.TemporaryDirectory() as directory:
            file_path = Path(directory) / "image.dream3d"
            written = nx.WriteDREAM3DFilter.execute(
                data_structure=source, export_file_path=file_path, write_xdmf_file=False
            )
            self.assertFalse(written.errors)
            for action in (
                nx.ImportH5ObjectPathsAction(file_path, [image]),
                nx.ImportH5ObjectPathsAction(file_path, [image], use_default_geometry_values=True),
            ):
                destination = nx.DataStructure()
                self.apply_action(action, destination)
                self.assertEqual(destination[image].origin, (2.0, 3.0, 4.0))
                self.assertEqual(destination[image].spacing, (1.0, 2.0, 3.0))

    def test_create_image_geometry_returns_metadata_errors(self):
        path = data_path("Image")
        dims = (2, 2, 1)
        # The parameter bounds report -86201 (below the lower bound) and -86200 (not finite).
        for origin, spacing, parameter, value, filter_code, filter_text, action_code in (
            ((0.0, 0.0, 0.0), (1.0, 1.0, 0.0), "Spacing", "0", -86201, "Spacing (Z) must be greater than 0", -1556),
            ((0.0, 0.0, float("nan")), (1.0, 1.0, 1.0), "Origin", "nan", -86200, "Origin (Z) must be a finite number", -1557),
        ):
            with self.subTest(origin=origin, spacing=spacing):
                data_structure = nx.DataStructure()
                result = nx.create_image_geometry(data_structure, path, dims, origin, spacing)
                self.assertTrue(result.invalid())
                self.assertEqual(result.errors[0].code, filter_code)
                self.assertIn(filter_text, result.errors[0].message)
                self.assertNotIn(path, data_structure)

            action = nx.CreateImageGeometryAction(path, dims, origin, spacing, "Cells", nx.IGeometry.LengthUnit.Micrometer)
            for mode in (nx.IDataAction.Mode.Preflight, nx.IDataAction.Mode.Execute):
                with self.subTest(origin=origin, spacing=spacing, mode=mode):
                    data_structure = nx.DataStructure()
                    result = action.apply(data_structure, mode)
                    self.assertTrue(result.invalid())
                    self.assertEqual(result.errors[0].code, action_code)
                    self.assertIn("Geometry at 'Image'", result.errors[0].message)
                    self.assertIn(f"{parameter} on the Z axis", result.errors[0].message)
                    self.assertIn(f"Received {value}.", result.errors[0].message)
                    self.assertNotIn(path, data_structure)

    def test_data_store_resize_retains_values_and_reports_allocation_failure(self):
        store = nx.Int32DataStore([2], [1], 7)
        view = store.npview()
        view.reshape(-1)[:] = [11, 22]
        del view

        self.assertIsNone(store.resize_tuples([4]))
        self.assertEqual(list(store.tdims), [4])
        self.assertEqual([store[index] for index in range(len(store))], [11, 22, 7, 7])

        self.assert_resize_error(lambda: store.resize_tuples([MAX_TUPLE_COUNT]))
        self.assertEqual(list(store.tdims), [4])
        self.assertEqual([store[index] for index in range(len(store))], [11, 22, 7, 7])

    def test_numeric_array_resize_retains_values_and_reports_allocation_failure(self):
        data_structure = nx.DataStructure()
        array_path = data_path("NumericArray")
        self.apply_action(nx.CreateArrayAction(nx.DataType.int32, [2], [1], array_path, "", "5"), data_structure)
        array = data_structure[array_path]

        view = array.npview()
        view.reshape(-1)[:] = [31, 32]
        del view

        self.assertIsNone(array.resize_tuples([3]))
        self.assertEqual(list(array.tdims), [3])
        view = array.npview()
        self.assertEqual(view.reshape(-1).tolist(), [31, 32, 5])
        del view

        self.assert_resize_error(lambda: array.resize_tuples([MAX_TUPLE_COUNT]))
        self.assertEqual(list(array.tdims), [3])
        view = array.npview()
        self.assertEqual(view.reshape(-1).tolist(), [31, 32, 5])
        del view

    def test_string_array_resize_retains_values_and_reports_allocation_failure(self):
        data_structure = nx.DataStructure()
        array_path = data_path("Strings")
        self.apply_action(nx.CreateStringArrayAction([2], array_path, "initial"), data_structure)
        array = data_structure[array_path]
        array[0] = "first"
        array[1] = "second"

        self.assertIsNone(array.resize_tuples([3]))
        self.assertEqual(list(array.tdims), [3])
        self.assertEqual(array.values, ["first", "second", ""])

        self.assert_resize_error(lambda: array.resize_tuples([MAX_TUPLE_COUNT]))
        self.assertEqual(list(array.tdims), [3])
        self.assertEqual(array.values, ["first", "second", ""])

    def test_overflow_is_reported_when_constructing_an_action(self):
        shape = [MAX_TUPLE_COUNT, 3]
        with self.assertRaises(OverflowError):
            nx.CreateArrayAction(nx.DataType.int32, shape, [1], data_path("Values"))
        with self.assertRaises(OverflowError):
            nx.CreateStringArrayAction(shape, data_path("Names"))

    def test_known_tuple_metadata_and_action_keywords(self):
        for mode in (nx.IDataAction.Mode.Preflight, nx.IDataAction.Mode.Execute):
            for shape, expected_count in (([0], 0), ([1], 1), ([2, 3], 6)):
                with self.subTest(mode=mode, shape=shape):
                    data_structure = nx.DataStructure()
                    matrix_path = data_path("Rows")
                    values = data_path("Rows", "Values")
                    names = data_path("Rows", "Names")
                    neighbors = data_path("Rows", "Neighbors")
                    actions = (
                        nx.CreateAttributeMatrixAction(path=matrix_path, shape=shape),
                        nx.CreateArrayAction(type=nx.DataType.int32, t_dims=shape, c_dims=[2], path=values),
                        nx.CreateStringArrayAction(t_dims=shape, path=names),
                        nx.CreateNeighborListAction(type=nx.DataType.int32, tuple_count=shape, path=neighbors),
                    )
                    for action in actions:
                        result = action.apply(data_structure, mode)
                        self.assertTrue(result.valid(), [str(error) for error in result.errors])
                    matrix = data_structure[matrix_path]
                    self.assertIs(type(matrix.size), int)
                    self.assertEqual(matrix.size, expected_count)
                    for path in (matrix_path, values, names, neighbors):
                        self.assertEqual(data_structure[path].tuple_shape, shape)
                    self.assertEqual(data_structure[values].store.tdims, shape)
                    if mode == nx.IDataAction.Mode.Preflight:
                        with self.assertRaisesRegex(ValueError, "materialized"):
                            data_structure[values].npview()
                    else:
                        self.assertEqual(data_structure[values].npview().shape, (*shape, 2))

    def test_pending_matrix_resolves_its_children_together(self):
        matrix = data_path("Rows")
        values = data_path("Rows", "Values")
        names = data_path("Rows", "Names")
        neighbors = data_path("Rows", "Neighbors")
        for mode in (nx.IDataAction.Mode.Preflight, nx.IDataAction.Mode.Execute):
            for shape in ([0], [1], [2, 3]):
                with self.subTest(mode=mode, shape=shape):
                    data = nx.DataStructure()
                    actions = (
                        nx.CreateAttributeMatrixAction(path=matrix, shape=None),
                        nx.CreateArrayAction(type=nx.DataType.int32, t_dims=None, c_dims=[2], path=values, fill_value="17"),
                        nx.CreateStringArrayAction(t_dims=None, path=names, initialize_value="pending"),
                        nx.CreateNeighborListAction(type=nx.DataType.int32, tuple_count=None, path=neighbors),
                    )
                    for action in actions:
                        status = action.apply(data, mode)
                        self.assertTrue(status.valid(), status.errors)
                    self.assertIsNone(data[matrix].size)
                    with self.assertRaisesRegex(RuntimeError, "execution-dependent"):
                        len(data[names])
                    self.assertIsNone(data[values].store.tdims)
                    self.assertEqual(data[values].cdims, [2])
                    for path in (matrix, values, names, neighbors):
                        self.assertIsNone(data[path].tuple_shape)
                    with self.assertRaisesRegex(ValueError, "materialized"):
                        data[values].npview()
                    data[matrix].resize_tuples(shape)
                    for path in (matrix, values, names, neighbors):
                        self.assertEqual(data[path].tuple_shape, shape)
                    self.assertEqual(data[matrix].size, int(np.prod(shape)))
                    if mode == nx.IDataAction.Mode.Execute:
                        np.testing.assert_array_equal(data[values].npview(), np.full((*shape, 2), 17, dtype=np.int32))
                        self.assertEqual(list(data[names]), ["pending"] * int(np.prod(shape)))
                    else:
                        with self.assertRaisesRegex(ValueError, "materialized"):
                            data[values].npview()

    def test_example_initializer_can_preflight_pending_cells(self):
        source = (Path(__file__).resolve().parents[1] / "plugins" / "ExamplePlugin" / "src"
                  / "ExamplePlugin" / "InitializeData.py")
        spec = importlib.util.spec_from_file_location("initialize_data", source)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        initializer = nx.PyFilter(module.InitializeDataPythonFilter())
        for shape, expected in ((None, []), ([1, 1, 2], []), ([2], [-5560])):
            with self.subTest(shape=shape):
                data = nx.DataStructure()
                image = data_path("Grid")
                created = nx.create_image_geometry(data, image, (2, 1, 1), (0.0, 0.0, 0.0), (1.0, 1.0, 1.0))
                self.assertTrue(created.valid(), created.errors)
                values = data_path("Values")
                status = nx.CreateArrayAction(nx.DataType.int32, shape, [1], values).apply(data, nx.IDataAction.Mode.Preflight)
                self.assertTrue(status.valid(), status.errors)
                result = initializer.preflight2(data, cell_arrays=[values], input_image_geometry_path=image)
                self.assertEqual([error.code for error in result.get_result()], expected)

    def test_attribute_matrix_resize_propagates_numeric_child_failure(self):
        data_structure = nx.DataStructure()
        matrix_path = data_path("FeatureData")
        array_path = data_path("FeatureData", "Values")
        self.apply_action(nx.CreateAttributeMatrixAction(matrix_path, [2]), data_structure)
        self.apply_action(nx.CreateArrayAction(nx.DataType.int32, [2], [1], array_path, "", "9"), data_structure)

        matrix = data_structure[matrix_path]
        array = data_structure[array_path]
        view = array.npview()
        view[0] = 41
        del view

        self.assertIsNone(matrix.resize_tuples([3]))
        self.assertEqual(list(matrix.tuple_shape), [3])
        view = array.npview()
        self.assertEqual(view.reshape(-1).tolist(), [41, 9, 9])
        del view

        self.assert_resize_error(lambda: matrix.resize_tuples([MAX_TUPLE_COUNT]))
        self.assertEqual(list(array.tdims), [3])
        view = array.npview()
        self.assertEqual(view.reshape(-1).tolist(), [41, 9, 9])
        del view

    def test_edge_action_counts_are_independent(self):
        for edges, vertices in ((None, None), (1, None), (None, 0), (0, 0)):
            with self.subTest(edges=edges, vertices=vertices):
                data = nx.DataStructure()
                path = data_path("Lines")
                self.apply_action(nx.CreateEdgeGeometryAction(path, edges, vertices, "Points", "Segments", "XYZ", "Pairs"), data)
                mesh = data[path]
                self.assertEqual(mesh.vertices.tdims, None if vertices is None else [vertices])
                self.assertEqual(mesh.edges.tdims, None if edges is None else [edges])
                self.assertEqual(mesh.vertex_data.tuple_shape, mesh.vertices.tdims)
                self.assertEqual(mesh.edge_data.tuple_shape, mesh.edges.tdims)
                mesh.resize_vertices(3)
                mesh.resize_edges(2)
                self.assertEqual(mesh.vertices.tdims, [3])
                self.assertEqual(mesh.edges.tdims, [2])

    def test_geometry_role_resizes_update_shared_list_and_attribute_matrix(self):
        data_structure = nx.DataStructure()

        vertex_path = data_path("VertexGeometry")
        self.apply_action(nx.CreateVertexGeometryAction(vertex_path, 2, "VertexData", "Vertices"), data_structure)
        vertex_geometry = data_structure[vertex_path]
        self.assertIsNone(vertex_geometry.resize_vertices(5))
        self.assertEqual(list(vertex_geometry.vertices.tdims), [5])
        self.assertEqual(list(vertex_geometry.vertex_data.tuple_shape), [5])

        edge_path = data_path("EdgeGeometry")
        self.apply_action(nx.CreateEdgeGeometryAction(edge_path, 2, 3, "VertexData", "EdgeData", "Vertices", "Edges"), data_structure)
        edge_geometry = data_structure[edge_path]
        self.assertIsNone(edge_geometry.resize_edges(6))
        self.assertEqual(list(edge_geometry.edges.tdims), [6])
        self.assertEqual(list(edge_geometry.edge_data.tuple_shape), [6])

        triangle_path = data_path("TriangleGeometry")
        self.apply_action(nx.CreateTriangleGeometryAction(triangle_path, 2, 3, "VertexData", "FaceData", "Vertices", "Faces"), data_structure)
        triangle_geometry = data_structure[triangle_path]
        self.assertIsNone(triangle_geometry.resize_faces(7))
        self.assertEqual(list(triangle_geometry.faces.tdims), [7])
        self.assertEqual(list(triangle_geometry.face_data.tuple_shape), [7])

        hexahedral_path = data_path("HexahedralGeometry")
        self.apply_action(nx.CreateHexahedralGeometryAction(hexahedral_path, 2, 8, "VertexData", "PolyhedraData", "Vertices", "Polyhedra"), data_structure)
        hexahedral_geometry = data_structure[hexahedral_path]
        self.assertIsNone(hexahedral_geometry.resize_polyhedra(8))
        self.assertEqual(list(hexahedral_geometry.polyhedra.tdims), [8])
        self.assertEqual(list(hexahedral_geometry.polyhedra_data.tuple_shape), [8])

    def test_triangle_and_quad_resize_faces_updates_only_the_face_matrix(self):
        for geometry_type, name in ((nx.CreateTriangleGeometryAction, "TriangleGeometry"), (nx.CreateQuadGeometryAction, "QuadGeometry")):
            with self.subTest(geometry=name):
                data_structure = nx.DataStructure()
                geometry_path = data_path(name)
                edge_matrix_path = data_path(name, "SeparateEdgeData")
                self.apply_action(geometry_type(geometry_path, 2, 4, "VertexData", "FaceData", "Vertices", "Faces"), data_structure)
                self.apply_action(nx.CreateAttributeMatrixAction(edge_matrix_path, [2]), data_structure)
                geometry = data_structure[geometry_path]

                self.assertIsNone(geometry.resize_faces(5))
                self.assertEqual(list(geometry.faces.tdims), [5])
                self.assertEqual(list(geometry.face_data.tuple_shape), [5])
                self.assertEqual(list(data_structure[edge_matrix_path].tuple_shape), [2])

    def test_missing_geometry_matrices_raise_contextual_runtime_errors(self):
        scenarios = (
            (nx.CreateVertexGeometryAction, (2, "VertexData", "Vertices"), "VertexGeometry", "VertexData", "vertex", "resize_vertices"),
            (nx.CreateEdgeGeometryAction, (2, 3, "VertexData", "EdgeData", "Vertices", "Edges"), "EdgeGeometry", "EdgeData", "edge", "resize_edges"),
            (nx.CreateTriangleGeometryAction, (2, 4, "VertexData", "FaceData", "Vertices", "Faces"), "TriangleGeometry", "FaceData", "face", "resize_faces"),
            (nx.CreateHexahedralGeometryAction, (2, 8, "VertexData", "PolyhedraData", "Vertices", "Polyhedra"), "HexahedralGeometry", "PolyhedraData", "polyhedra", "resize_polyhedra"),
        )

        for action_type, arguments, geometry_name, matrix_name, role, resize_name in scenarios:
            with self.subTest(geometry=geometry_name, role=role):
                data_structure = nx.DataStructure()
                geometry_path = data_path(geometry_name)
                self.apply_action(action_type(geometry_path, *arguments), data_structure)
                geometry = data_structure[geometry_path]
                self.assertTrue(data_structure.remove(data_path(geometry_name, matrix_name)))

                with self.assertRaisesRegex(RuntimeError, rf"Geometry '{geometry_name}' has no {role} attribute matrix"):
                    getattr(geometry, resize_name)(5)

    def test_geometry_list_failure_preserves_its_attribute_matrix(self):
        data_structure = nx.DataStructure()
        geometry_path = data_path("VertexGeometry")
        self.apply_action(nx.CreateVertexGeometryAction(geometry_path, 2, "VertexData", "Vertices"), data_structure)
        geometry = data_structure[geometry_path]

        message = self.assert_resize_error(lambda: geometry.resize_vertices(MAX_TUPLE_COUNT))
        self.assertIn("DataStore resize to shape", message)
        self.assertEqual(list(geometry.vertex_data.tuple_shape), [2])

    def test_create_array_action_supports_legacy_and_explicit_fill_values(self):
        data_structure = nx.DataStructure()
        legacy_path = data_path("Legacy")
        zero_path = data_path("ZeroFill")
        filled_path = data_path("Filled")

        self.apply_action(nx.CreateArrayAction(nx.DataType.int32, [2], [2, 2], legacy_path), data_structure)
        self.apply_action(nx.CreateArrayAction(nx.DataType.int32, [2], [2, 2], zero_path, "", "0"), data_structure)
        self.apply_action(nx.CreateArrayAction(nx.DataType.int32, [2], [2, 2], filled_path, "", "17"), data_structure)

        self.assertEqual(list(data_structure[legacy_path].tdims), [2])
        self.assertEqual(list(data_structure[legacy_path].cdims), [2, 2])

        zero_view = data_structure[zero_path].npview()
        self.assertEqual(zero_view.shape, (2, 2, 2))
        self.assertEqual(zero_view.tolist(), [[[0, 0], [0, 0]], [[0, 0], [0, 0]]])
        del zero_view

        filled_view = data_structure[filled_path].npview()
        self.assertEqual(filled_view.shape, (2, 2, 2))
        self.assertEqual(filled_view.tolist(), [[[17, 17], [17, 17]], [[17, 17], [17, 17]]])
        del filled_view


if __name__ == "__main__":
    unittest.main()
