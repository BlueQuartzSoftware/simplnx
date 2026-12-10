"""Check that exported Python preserves scalar and vector float arguments."""

import ast
import math
import struct
import unittest

import nximageprocessing as nximg
import simplnx as nx
import simplnx_utilities


def exported_arguments(filter_object, arguments):
    """Read the literal arguments from one generated filter call."""
    pipeline = nx.Pipeline()
    pipeline.append(filter_object, arguments)
    program = simplnx_utilities.generate_python_pipeline(pipeline)
    call = next(
        statement.value
        for statement in ast.parse(program).body
        if isinstance(statement, ast.Assign)
        and isinstance(statement.value, ast.Call)
        and isinstance(statement.value.func, ast.Attribute)
        and statement.value.func.attr == "execute"
    )
    literals = {keyword.arg: ast.literal_eval(keyword.value) for keyword in call.keywords if keyword.arg in arguments}
    return program, literals


class PythonExportPrecisionTest(unittest.TestCase):
    def test_finite_float64_uses_a_round_trip_literal(self):
        alpha = math.nextafter(-101.0, 0.0)
        program, arguments = exported_arguments(nximg.SigmoidImageFilter(), {"alpha": alpha, "beta": 1e-13})

        self.assertEqual(arguments, {"alpha": alpha, "beta": 1e-13})
        compile(program, "<generated scalar parameters>", "exec")

    def test_vector_float64_preserves_each_component(self):
        coordinates = [math.nextafter(-101.0, 0.0), 1e-13, 0.1]
        _, arguments = exported_arguments(nx.CropImageGeometryFilter(), {"min_coord": coordinates})

        self.assertEqual(arguments["min_coord"], coordinates)

    def test_scalar_float32_preserves_stored_bits_and_short_literals(self):
        adjacent = 1.9000000953674316
        program, arguments = exported_arguments(nximg.AdaptiveHistogramEqualizationImageFilter(), {"alpha": adjacent, "beta": 1e-13})

        self.assertEqual(
            struct.pack("!ff", arguments["alpha"], arguments["beta"]),
            struct.pack("!ff", adjacent, 1e-13),
        )
        ordinary, _ = exported_arguments(nximg.AdaptiveHistogramEqualizationImageFilter(), {"alpha": 0.1})
        self.assertIn("alpha=0.1,", ordinary)
        compile(program, "<generated Float32 parameters>", "exec")

    def test_vector_float32_preserves_component_bits(self):
        origin = [1e-13, 1.9000000953674316, 0.1]
        _, arguments = exported_arguments(nx.CreateImageGeometryFilter(), {"origin": origin})

        self.assertEqual(struct.pack("!fff", *arguments["origin"]), struct.pack("!fff", *origin))


if __name__ == "__main__":
    unittest.main()
