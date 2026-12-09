"""Check scalar precision in exported Python pipelines."""

import math
import unittest

import nximageprocessing as nximg
import simplnx as nx
import simplnx_utilities


class PythonExportPrecisionTest(unittest.TestCase):
    def test_finite_float64_uses_a_round_trip_literal(self):
        alpha = math.nextafter(-101.0, 0.0)
        pipeline = nx.Pipeline()
        pipeline.append(nximg.SigmoidImageFilter(), {"alpha": alpha})
        pipeline.append(nximg.AdaptiveHistogramEqualizationImageFilter(), {"alpha": 0.1})

        program = simplnx_utilities.generate_python_pipeline(pipeline)

        self.assertIn(f"alpha={alpha!r},", program)
        self.assertIn("alpha=0.1,", program)
        compile(program, "<generated scalar parameters>", "exec")


if __name__ == "__main__":
    unittest.main()
