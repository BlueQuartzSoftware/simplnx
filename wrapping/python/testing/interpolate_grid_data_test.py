# Interpolate Grid Data needs SciPy, which the CI Python environment does not install, so this test is not
# registered with CTest. Run it by hand in an environment that has SciPy, with the simplnx module on PYTHONPATH:
#   PYTHONPATH=<build>/<simplnx module dir> python wrapping/python/testing/interpolate_grid_data_test.py
import importlib
from pathlib import Path
import sys
from types import ModuleType
import unittest
from unittest.mock import patch

import numpy as np
import simplnx as nx


def load_filter_class():
    # Import only this filter, not the whole toolkit package, whose other filters need optional modules.
    toolkit = ModuleType("_test_interpolate_grid_data")
    toolkit.__path__ = [str(Path(__file__).resolve().parents[1] / "plugins" / "NXDataAnalysisToolkit"
                            / "src" / "NXDataAnalysisToolkit")]
    with patch.dict(sys.modules, {toolkit.__name__: toolkit}):
        return importlib.import_module(f"{toolkit.__name__}.InterpolateGridDataFilter").InterpolateGridDataFilter


InterpolateGridDataFilter = load_filter_class()


class InterpolateGridDataTest(unittest.TestCase):
    def setUp(self):
        self.data_structure = nx.DataStructure()

    def create_array(self, name, data_type, tuple_shape, component_shape, values):
        path = nx.DataPath([name])
        result = nx.CreateArrayAction(data_type, tuple_shape, component_shape, path, "").apply(
            self.data_structure, nx.IDataAction.Mode.Execute)
        self.assertTrue(result.valid(), result.errors)
        view = self.data_structure[path].store.npview()
        view[...] = np.reshape(np.asarray(values), view.shape)
        return path

    def arguments(self, source_points, source_values, target_points):
        return {
            InterpolateGridDataFilter.INPUT_POINTS_ARRAY_PATH: source_points,
            InterpolateGridDataFilter.INPUT_DATA_ARRAY_PATH: source_values,
            InterpolateGridDataFilter.TARGET_POINTS_ARRAY_PATH: target_points,
            InterpolateGridDataFilter.INTERPOLATION_METHOD: InterpolateGridDataFilter.InterpolationMethod.NEAREST.value,
            InterpolateGridDataFilter.USE_FILL_VALUE: False,
            InterpolateGridDataFilter.FILL_VALUE: 0.0,
            InterpolateGridDataFilter.RESCALE_POINTS_TO_UNIT_CUBE: False,
            InterpolateGridDataFilter.INTERPOLATED_DATA_ARRAY_PATH: nx.DataPath(["Interpolated"]),
        }

    def run_filter(self, **args):
        filter_instance = nx.PyFilter(InterpolateGridDataFilter())
        result = filter_instance.execute2(self.data_structure, **args)
        self.assertTrue(result, result.errors)
        return self.data_structure[nx.DataPath(["Interpolated"])]

    def preflight_error_codes(self, **args):
        result = nx.PyFilter(InterpolateGridDataFilter()).preflight2(self.data_structure, **args)
        return [error.code for error in result.get_result()]

    def test_equivalent_point_component_shapes(self):
        # (source shape, target shape): the {2} control and the shapes that failed in SciPy before the reshape.
        for source_shape, target_shape in (([2], [2]), ([1, 2], [2]), ([2, 1], [2]), ([2], [1, 2])):
            with self.subTest(source_shape=source_shape, target_shape=target_shape):
                self.setUp()
                source = self.create_array("Source", nx.DataType.float32, [2], source_shape, [[0, 0], [1, 1]])
                values = self.create_array("Values", nx.DataType.float32, [2], [1], [20, 30])
                target = self.create_array("Target", nx.DataType.float32, [2], target_shape, [[0.1, 0.1], [0.9, 0.9]])
                output = self.run_filter(**self.arguments(source, values, target))
                self.assertEqual(list(output.tdims), [2])
                self.assertEqual(list(output.cdims), [1])
                np.testing.assert_array_equal(output.store.npview().reshape(-1), [20, 30])

    def test_multidimensional_target_keeps_value_component_shape(self):
        source = self.create_array("Source", nx.DataType.float64, [3], [2], [[0, 0], [1, 0], [0, 1]])
        # Each source point has a 2 x 2 int32 matrix.
        matrices = [[[1, 2], [3, 4]], [[5, 6], [7, 8]], [[9, 10], [11, 12]]]
        values = self.create_array("Values", nx.DataType.int32, [3], [2, 2], matrices)
        # A 2 x 2 grid of target points: nearest source points 0, 1, 2 and 1.
        target = self.create_array("Target", nx.DataType.float64, [2, 2], [2],
                                   [[0.1, 0.1], [0.9, 0.1], [0.1, 0.9], [0.8, 0.2]])
        output = self.run_filter(**self.arguments(source, values, target))
        self.assertEqual(output.data_type, nx.DataType.int32)
        self.assertEqual(list(output.tdims), [2, 2])
        self.assertEqual(list(output.cdims), [2, 2])
        expected = np.reshape(np.asarray([matrices[0], matrices[1], matrices[2], matrices[1]], dtype=np.int32), (2, 2, 2, 2))
        np.testing.assert_array_equal(output.store.npview(), expected)

    def test_pending_points_defer_counts_but_preserve_coordinate_checks(self):
        for name, dimensions, components in (("Points", None, 2), ("Data", [3], 1), ("Target", None, 2), ("Other", None, 3)):
            action = nx.CreateArrayAction(nx.DataType.float32, dimensions, [components], nx.DataPath([name]))
            result = action.apply(self.data_structure, nx.IDataAction.Mode.Preflight)
            self.assertTrue(result.valid(), result.errors)
        for name, expected in (("Target", []), ("Other", [-1002])):
            args = self.arguments(nx.DataPath(["Points"]), nx.DataPath(["Data"]), nx.DataPath([name]))
            self.assertEqual(self.preflight_error_codes(**args), expected)

    def test_preflight_rejects_mismatched_points(self):
        source = self.create_array("Source", nx.DataType.float32, [2], [2], [[0, 0], [1, 1]])
        values = self.create_array("Values", nx.DataType.float32, [3], [1], [20, 30, 40])
        target = self.create_array("Target", nx.DataType.float32, [2], [2], [[0.1, 0.1], [0.9, 0.9]])
        self.assertEqual(self.preflight_error_codes(**self.arguments(source, values, target)), [-1000])

        matching_values = self.create_array("Matching Values", nx.DataType.float32, [2], [1], [20, 30])
        target_3d = self.create_array("Target 3D", nx.DataType.float32, [2], [3], [[0.1, 0.1, 0], [0.9, 0.9, 0]])
        self.assertEqual(self.preflight_error_codes(**self.arguments(source, matching_values, target_3d)), [-1002])


if __name__ == "__main__":
    unittest.main()
