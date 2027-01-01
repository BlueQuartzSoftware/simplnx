"""Contour shape checks for an environment with the toolkit's OpenCV dependency."""
import importlib.util
from pathlib import Path
import unittest
from unittest.mock import patch

import numpy as np
import simplnx as nx


def load_filter():
    path = (Path(__file__).resolve().parents[1] / "plugins" / "NXDataAnalysisToolkit" / "src"
            / "NXDataAnalysisToolkit" / "ContourDetectionFilter.py")
    spec = importlib.util.spec_from_file_location("contour_detection", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return nx.PyFilter(module.ContourDetectionFilter())


class ContourDetectionTest(unittest.TestCase):
    def test_contour_table(self):
        source = nx.DataPath(["Image"])
        table = nx.DataPath(["Contours"])
        args = dict(input_image_array=source, threshold_value=50.0, feature_id_array_name="Ids",
                    feature_attr_matrix_path=table, contour_perimeters_array_name="Perimeter",
                    contour_areas_array_name="Area")
        for count in (0, 1, 2):
            with self.subTest(count=count):
                data = nx.DataStructure()
                shape = [1, 8, 12]
                action = nx.CreateArrayAction(nx.DataType.uint8, shape, [1], source, "", "0")
                result = action.apply(data, nx.IDataAction.Mode.Execute)
                self.assertTrue(result.valid(), result.errors)
                pixels = data[source].npview()
                for column in (1, 7)[:count]:
                    pixels[0, 1:4, column:column + 3, 0] = 255
                detector = load_filter()
                # The Python result exposes errors but does not expose its action list.
                # Apply the real declarations to an independent preview as the filter appends them.
                preview = nx.DataStructure()
                self.assertTrue(action.apply(preview, nx.IDataAction.Mode.Preflight).valid())
                append = nx.OutputActions.append_action

                def apply_preview(actions, declaration):
                    status = declaration.apply(preview, nx.IDataAction.Mode.Preflight)
                    self.assertTrue(status.valid(), status.errors)
                    append(actions, declaration)

                with patch.object(nx.OutputActions, "append_action", apply_preview):
                    self.assertEqual(detector.preflight2(data, **args).get_result(), [])
                self.assertEqual(preview[nx.DataPath(["Ids"])].tuple_shape, shape)
                self.assertIsNone(preview[table].size)
                for name in ("Area", "Perimeter"):
                    self.assertIsNone(preview[table.create_child_path(name)].tuple_shape)
                result = detector.execute2(data, **args)
                self.assertTrue(result, result.errors)
                self.assertEqual(data[table].tuple_shape, [count])
                self.assertEqual(data[nx.DataPath(["Ids"])].tuple_shape, shape)
                # OpenCV measures the polygon through the pixel centers of each 3 by 3 block.
                for name, value in (("Perimeter", 8), ("Area", 4)):
                    array = data[table.create_child_path(name)]
                    self.assertEqual(array.tuple_shape, [count])
                    np.testing.assert_array_equal(array.npview(), np.full((count, 1), value))


if __name__ == "__main__":
    unittest.main()
