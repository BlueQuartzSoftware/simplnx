"""CLI and Peregrine integration tests for a simplnx environment with h5py."""
import importlib
from pathlib import Path
import sys
import tempfile
from types import ModuleType
import unittest
from unittest.mock import patch

import h5py
import numpy as np
import simplnx as nx


def load_filter(name):
    package = ModuleType("_test_edge_readers")
    package.__path__ = [str(Path(__file__).resolve().parents[1] / "plugins" / "NXDataAnalysisToolkit"
                            / "src" / "NXDataAnalysisToolkit")]
    with patch.dict(sys.modules, {package.__name__: package}):
        return nx.PyFilter(getattr(importlib.import_module(f"{package.__name__}.{name}"), name)())


class EdgeReaderTest(unittest.TestCase):
    def preview_and_execute(self, reader, args):
        preview, data = nx.DataStructure(), nx.DataStructure()
        append = nx.OutputActions.append_action

        def capture(actions, declaration):
            status = declaration.apply(preview, nx.IDataAction.Mode.Preflight)
            self.assertTrue(status.valid(), status.errors)
            append(actions, declaration)

        with patch.object(nx.OutputActions, 'append_action', capture):
            self.assertEqual(reader.preflight2(data, **args).get_result(), [])
        result = reader.execute2(data, **args)
        self.assertTrue(result, result.errors)
        return preview, data

    def test_cli(self):
        with tempfile.TemporaryDirectory() as folder:
            file = Path(folder) / 'test.cli'
            file.write_text('$$HEADERSTART\n$$UNITS/1\n$$HEADEREND\n$$GEOMETRYSTART\n'
                            '$$LAYER/1\n$$HATCHES/1,2,0,0,1,0,1,0,2,0\n$$GEOMETRYEND\n')
            path = nx.DataPath(['Lines'])
            before, after = self.preview_and_execute(
                load_filter("CliReaderFilter"), dict(cli_file_path=file, output_edge_geom_path=path))
            self.assertIsNone(before[path].edges.tdims)
            self.assertIsNone(before[path].vertices.tdims)
            self.assertIsNone(before[nx.DataPath(['Lines', 'Edge Data', 'Edge Types'])].tdims)
            self.assertEqual(after[path].edge_data.tuple_shape, [2])
            self.assertEqual(after[path].vertex_data.tuple_shape, [4])
            np.testing.assert_array_equal(after[path].edges.npview(), [[0, 1], [2, 3]])

    def test_peregrine(self):
        with tempfile.TemporaryDirectory() as folder:
            file = Path(folder) / 'test.h5'
            with h5py.File(file, 'w') as h5:
                for dim in ('x', 'y'):
                    h5.attrs[f'printer/{dim}_real_dimension'] = 10.0
                    h5.attrs[f'printer/{dim}_camera_dimension'] = 10
                h5.attrs['material/layer_thickness'] = 0.5
                scans = h5.create_group('scans')
                scans['0'] = [[0, 1, 0, 0, 3], [1, 2, 0, 0, 4]]
                scans['1'] = [[3, 4, 1, 1, 5]]
                scans['2'] = np.empty((0, 5))
            path = nx.DataPath(['Scan Data'])
            for interval, expected_edges, vertices, times in (
                (None, [[0, 1], [1, 2], [3, 4]], 5, [3, 4, 5]),
                ([0, 0], [[0, 1], [1, 2]], 3, [3, 4]),
                ([1, 1], [[0, 1]], 2, [5]),
                ([2, 2], [], 0, []),
            ):
                with self.subTest(interval=interval):
                    args = dict(input_file_path=file, read_scan_datasets=True, time_of_travel_array_name='Time')
                    if interval is not None:
                        args.update(enable_scan_data_subvolume=True, scan_data_subvolume_minmax=interval)
                    before, after = self.preview_and_execute(load_filter("ReadPeregrineHDF5File"), args)
                    self.assertEqual(before[path].edges.tdims, [len(expected_edges)])
                    self.assertEqual(before[path].vertex_data.tuple_shape, None if vertices else [0])
                    self.assertEqual(after[path].vertices.tdims, [vertices])
                    self.assertEqual(after[path].vertex_data.tuple_shape, [vertices])
                    if vertices:
                        np.testing.assert_array_equal(after[path].edges.npview(), expected_edges)
                        np.testing.assert_array_equal(after[nx.DataPath(['Scan Data', 'Edge Data', 'Time'])].npview().reshape(-1), times)


if __name__ == '__main__':
    unittest.main()
