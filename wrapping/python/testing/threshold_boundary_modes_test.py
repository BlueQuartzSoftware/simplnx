import json
import math
import struct
import tempfile
import unittest
from pathlib import Path

import nximageprocessing as nximg
import simplnx as nx
import simplnx_utilities

THRESHOLD = nximg.ThresholdMaximumConnectedComponentsImageFilter
MODE = "upper_boundary_mode_index"
CUTOFF = "upper_boundary"
NEAR_101 = math.nextafter(101.0, 0.0)
INPUT = nx.DataPath("Image/Cells/Input")
MASK = nx.DataPath("Image/Cells/Mask")


def threshold_args():
    return {
        "input_image_geometry_path": nx.DataPath("Image"),
        "input_image_data_path": INPUT,
        "output_array_name": "Mask",
    }


def read_args(path):
    return {
        "file_name": path,
        "output_geometry_path": nx.DataPath("Image"),
        "cell_attribute_matrix_name": "Cells",
        "image_data_array_name": "Input",
    }


class ThresholdBoundaryModesTest(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)
        self.image = self.root / "input.mha"
        self.image.write_bytes(
            b"ObjectType = Image\nNDims = 3\nBinaryData = True\nBinaryDataByteOrderMSB = False\n"
            b"DimSize = 2 1 1\nElementType = MET_INT\nElementDataFile = LOCAL\n" + struct.pack("<ii", 100, 101)
        )

    def read_mask(self, path):
        data = nx.DataStructure()
        result = nx.ReadDREAM3DFilter.execute(
            data_structure=data, import_data_object=nx.Dream3dImportParameter.ImportData(file_path=path)
        )
        self.assertTrue(result, result.errors)
        return data[MASK].npview().reshape(-1).tolist()

    def test_direct_calls_with_and_without_mode(self):
        for args, expected, warnings in (
            ({CUTOFF: NEAR_101}, [1, 0], []),
            ({MODE: 0, CUTOFF: -3.5}, [0, 0], [-28615]),
            ({MODE: 1, CUTOFF: -3.5}, [1, 1], []),
            ({MODE: 2, CUTOFF: 255.0}, [0, 0], []),
        ):
            with self.subTest(args=args):
                data = nx.DataStructure()
                self.assertTrue(nximg.ReadMhaFileFilter.execute(data_structure=data, **read_args(self.image)))
                call = {**threshold_args(), **args}
                self.assertEqual(THRESHOLD().preflight2(data, **call).get_result(), [])
                result = THRESHOLD.execute(data_structure=data, **call)
                self.assertTrue(result, result.errors)
                self.assertEqual([warning.code for warning in result.warnings], warnings)
                self.assertEqual(data[MASK].npview().reshape(-1).tolist(), expected)

    def test_pipeline_file_to_executable_python(self):
        source = self.root / "source.d3dpipeline"
        saved = self.root / "saved.d3dpipeline"
        output = self.root / "output.dream3d"
        pipeline = nx.Pipeline()
        pipeline.append(nximg.ReadMhaFileFilter(), read_args(self.image))
        pipeline.append(THRESHOLD(), threshold_args())
        pipeline.append(nx.WriteDREAM3DFilter(), {"export_file_path": output, "write_xdmf_file": False})
        pipeline.to_file(source)
        template = source.read_text(encoding="utf-8")
        for version, old_cutoff, mode, cutoff, expected, warning_codes in (
            (1, NEAR_101, 0, NEAR_101, [1, 0], []),
            (1, 255.0, 0, 255.0, [1, 1], []),
            (2, -3.5, 0, -3.5, [0, 0], [-28615]),
            (2, "+Infinity", 1, 65536.0, [1, 1], []),
            (2, "-Infinity", 2, 65536.0, [0, 0], []),
            (3, NEAR_101, 0, NEAR_101, [1, 0], []),
            (3, NEAR_101, 1, NEAR_101, [1, 1], []),
            (3, NEAR_101, 2, NEAR_101, [0, 0], []),
            (3, -3.5, 1, -3.5, [1, 1], []),
            (3, 255.0, 2, 255.0, [0, 0], []),
        ):
            with self.subTest(version=version, old_cutoff=old_cutoff, mode=mode):
                fixture = json.loads(template)
                step = fixture["pipeline"][1]
                step["comments"] = "Retain this note"
                args = step["args"]
                args["parameters_version"] = version
                args[CUTOFF] = old_cutoff if version == 1 else {"value": old_cutoff, "version": 2 if version == 2 else 1}
                if version < 3:
                    del args[MODE]
                else:
                    args[MODE]["value"] = mode
                source.write_text(json.dumps(fixture, allow_nan=False), encoding="utf-8")
                nx.Pipeline.from_file(source).to_file(saved)
                restored = json.loads(saved.read_text(encoding="utf-8"))["pipeline"][1]
                self.assertEqual(restored["filter"], step["filter"])
                self.assertEqual(restored["comments"], step["comments"])
                self.assertEqual(restored["args"]["parameters_version"], 3)
                self.assertEqual(restored["args"][MODE], {"version": 1, "value": mode})
                self.assertIs(type(restored["args"][MODE]["value"]), int)
                self.assertEqual(restored["args"][CUTOFF], {"version": 1, "value": cutoff})
                reopened = nx.Pipeline.from_file(saved)
                native = reopened.execute(nx.DataStructure())
                self.assertTrue(native.valid(), native.errors)
                self.assertEqual([warning.code for warning in native.warnings], warning_codes)
                native_mask = self.read_mask(output)
                self.assertEqual(native_mask, expected)
                output.unlink()
                program = simplnx_utilities.generate_python_pipeline(reopened)
                self.assertIn(f"{CUTOFF}={cutoff!r},", program)
                self.assertIn(f"{MODE}={mode},", program)
                exec(compile(program, "<generated threshold pipeline>", "exec"), {})
                self.assertEqual(self.read_mask(output), native_mask)
                output.unlink()

    def test_invalid_mode_rejects_load(self):
        path = self.root / "mode.d3dpipeline"
        pipeline = nx.Pipeline()
        pipeline.append(THRESHOLD(), threshold_args())
        pipeline.to_file(path)
        fixture = json.loads(path.read_text(encoding="utf-8"))
        fixture["pipeline"][0]["args"][MODE]["value"] = 3
        path.write_text(json.dumps(fixture), encoding="utf-8")
        with self.assertRaises(RuntimeError) as load_error:
            nx.Pipeline.from_file(path)
        self.assertIn("-28641", str(load_error.exception))
        self.assertIn("-5435", str(load_error.exception))
        self.assertIn("Upper Boundary Mode 3", str(load_error.exception))

    def test_invalid_mode_preserves_existing_save(self):
        path = self.root / "existing.d3dpipeline"
        invalid = nx.Pipeline()
        invalid.append(THRESHOLD(), {**threshold_args(), MODE: 3})
        contents = b"Existing destination must survive a rejected save.\n"
        path.write_bytes(contents)
        with self.assertRaisesRegex(RuntimeError, "Upper Boundary Mode 3"):
            invalid.to_file(path)
        self.assertEqual(path.read_bytes(), contents)

    def test_legacy_null_reports_repair_and_accepts_each_signed_token(self):
        path = self.root / "legacy.d3dpipeline"
        saved = self.root / "repaired.d3dpipeline"
        pipeline = nx.Pipeline()
        pipeline.append(THRESHOLD(), threshold_args())
        pipeline.to_file(path)
        template = path.read_text(encoding="utf-8")
        for version in (1, 2):
            with self.subTest(version=version):
                fixture = json.loads(template)
                args = fixture["pipeline"][0]["args"]
                args["parameters_version"] = version
                del args[MODE]
                args[CUTOFF] = None if version == 1 else {"version": 2, "value": None}
                path.write_text(json.dumps(fixture), encoding="utf-8")
                with self.assertRaises(RuntimeError) as error:
                    nx.Pipeline.from_file(path)
                message = str(error.exception)
                for expected in ("-28619", "-5435", "null Upper Boundary", "+Infinity", "-Infinity"):
                    self.assertIn(expected, message)

                for token, mode in (("+Infinity", 1), ("-Infinity", 2)):
                    with self.subTest(token=token):
                        args[CUTOFF] = token if version == 1 else {"version": 2, "value": token}
                        path.write_text(json.dumps(fixture), encoding="utf-8")
                        nx.Pipeline.from_file(path).to_file(saved)
                        step = json.loads(saved.read_text(encoding="utf-8"))["pipeline"][0]["args"]
                        self.assertEqual(step["parameters_version"], 3)
                        self.assertEqual(step[MODE], {"version": 1, "value": mode})
                        self.assertEqual(step[CUTOFF], {"version": 1, "value": 65536.0})

    def test_other_scalar_encoders(self):
        pipeline = nx.Pipeline()
        pipeline.append(nximg.SigmoidImageFilter(), {"alpha": -NEAR_101})
        pipeline.append(nximg.AdaptiveHistogramEqualizationImageFilter(), {"alpha": 0.1})
        program = simplnx_utilities.generate_python_pipeline(pipeline)
        self.assertIn(f"alpha={-NEAR_101!r},", program)
        self.assertIn("alpha=0.1,", program)
        compile(program, "<generated scalar parameters>", "exec")


if __name__ == "__main__":
    unittest.main()
