#include "BenchmarkRunner.hpp"
#include "BenchmarkPreferenceSnapshot.hpp"

#include "BenchmarkTiling.hpp"

// Reused from the golden-test harness for the data-dir path resolver (ip_golden::InputPath).
#include "ItkGoldenTestUtils.hpp"

#include "simplnx/Common/TypesUtility.hpp" // DataTypeToString
#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/FilterList.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp" // GetIOCollection

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace
{
using namespace nx::core;
using ip_bench::BenchmarkRow;

std::string FirstErrorMessage(const std::vector<Error>& errors)
{
  return errors.empty() ? "(no message)" : errors.front().message;
}

// Removes every DataObject NOT present in @p baseline (the set of IDs snapshotted right after the tiled input was
// built). Handles both in-place-output filters (an array under the shared cell AM) and new-geometry-output filters
// like MaximumProjection (a whole new ImageGeom). removeData recurses into children and is a no-op for IDs already
// gone, so removing a parent before a stale child ID is harmless. Cheap: a few map removals + freeing the output.
void CleanToBaseline(DataStructure& dataStructure, const std::unordered_set<DataObject::IdType>& baseline)
{
  const std::vector<DataObject::IdType> ids = dataStructure.getAllDataObjectIds(); // snapshot (removal mutates the structure)
  for(DataObject::IdType id : ids)
  {
    if(baseline.find(id) == baseline.end())
    {
      dataStructure.removeData(id);
    }
  }
}

std::unordered_set<DataObject::IdType> SnapshotIds(const DataStructure& dataStructure)
{
  const std::vector<DataObject::IdType> ids = dataStructure.getAllDataObjectIds();
  return {ids.begin(), ids.end()};
}

Result<DataPath> PrepareBenchmarkInput(DataStructure& dataStructure, const ip_bench::BenchmarkFilterSpec& spec, const DataPath& geometryPath, const std::string& cellAttributeMatrixName,
                                       const std::string& inputArrayName, usize targetVoxels, usize minZSlices, bool force2D, DataStorageMode storeMode)
{
  ip_bench::BenchmarkInputContext context;
  context.real_input_path = ip_golden::InputPath(spec.real_input_file);
  context.geometry_path = geometryPath;
  context.cell_attribute_matrix_name = cellAttributeMatrixName;
  context.input_array_name = inputArrayName;
  context.target_voxels = targetVoxels;
  context.min_z_slices = minZSlices;
  context.force_2d = force2D;
  context.store_mode = storeMode;

  if(spec.prepare_input)
  {
    return spec.prepare_input(dataStructure, context);
  }

  DataPath inputPath;
  Result<> buildResult =
      ip_bench::BuildTiledInput(dataStructure, context.real_input_path, geometryPath, cellAttributeMatrixName, inputArrayName, targetVoxels, minZSlices, storeMode, inputPath, force2D);
  return ConvertResultTo<DataPath>(std::move(buildResult), std::move(inputPath));
}

// Runs one (filter, config): resolves the filter by UUID, applies the spec's arg preset, does an un-timed preflight
// pre-check (to catch e.g. a key mismatch without aborting the sweep), then times execute() over warmup + repeats.
// Returns the median ms, or nullopt with @p note set to the skip/error reason. @p sentinel must already be active for
// the desired store mode.
std::optional<double> RunConfig(FilterList* filterList, const Uuid& uuid, DataStructure& dataStructure, const std::unordered_set<DataObject::IdType>& baseline,
                                const ip_bench::BenchmarkFilterSpec& spec, const DataPath& geom, const DataPath& input, const std::string& outName, int warmup, int repeats,
                                const std::optional<uint32>& projectionAxis, std::string& note)
{
  IFilter::UniquePointerType filter = filterList->createFilter(uuid);
  if(filter == nullptr)
  {
    note = fmt::format("could not create filter {}", uuid.str());
    return std::nullopt;
  }

  Arguments args;
  spec.set_args(args, geom, input, outName);
  if(spec.supports_projection_axis_override && projectionAxis.has_value())
  {
    args.insertOrAssign("projection_dimension", std::make_any<uint32>(*projectionAxis));
  }

  // Start from a clean slate: a prior config may have left an output object of the same name behind.
  CleanToBaseline(dataStructure, baseline);

  try
  {
    IFilter::PreflightResult pf = filter->preflight(dataStructure, args);
    if(pf.output_actions.invalid())
    {
      note = "preflight failed: " + FirstErrorMessage(pf.output_actions.errors());
      return std::nullopt;
    }
  } catch(const std::exception& ex)
  {
    note = std::string("preflight threw: ") + ex.what();
    return std::nullopt;
  }

  try
  {
    // Each timed iteration clears the previous run's output back to the tiled baseline, then executes. RunTimed times
    // the whole callable, but the tiled-input rebuild is NOT here (built once, outside) and the cleanup is O(#outputs)
    // while the filter execute() over the full volume dominates.
    const ip_bench::Timing t = ip_bench::RunTimed(
        [&]() {
          CleanToBaseline(dataStructure, baseline);
          const IFilter::ExecuteResult ex = filter->execute(dataStructure, args);
          if(ex.result.invalid())
          {
            throw std::runtime_error(FirstErrorMessage(ex.result.errors()));
          }
        },
        warmup, repeats);
    return t.median_ms;
  } catch(const std::exception& ex)
  {
    note = std::string("execute failed: ") + ex.what();
    return std::nullopt;
  }
}

// --- CSV formatting helpers ---------------------------------------------------

std::string CsvEscape(const std::string& field)
{
  if(field.find_first_of(",\"\n\r") == std::string::npos)
  {
    return field;
  }
  std::string escaped = "\"";
  for(char c : field)
  {
    if(c == '"')
    {
      escaped += '"';
    }
    escaped += c;
  }
  escaped += '"';
  return escaped;
}

std::string MsCell(const std::optional<double>& ms)
{
  return ms.has_value() ? fmt::format("{:.3f}", *ms) : "n/a";
}

std::string RatioCell(const std::optional<double>& num, const std::optional<double>& den)
{
  if(num.has_value() && den.has_value() && *den > 0.0)
  {
    return fmt::format("{:.3f}", *num / *den);
  }
  return {}; // blank when either side is missing
}

// Splits one CSV line into fields, honoring double-quoted fields (with "" escaping) so quoted notes containing commas
// survive a merge round-trip.
std::vector<std::string> ParseCsvLine(const std::string& line)
{
  std::vector<std::string> fields;
  std::string cur;
  bool inQuotes = false;
  for(usize i = 0; i < line.size(); ++i)
  {
    const char c = line[i];
    if(inQuotes)
    {
      if(c == '"')
      {
        if(i + 1 < line.size() && line[i + 1] == '"')
        {
          cur += '"';
          ++i;
        }
        else
        {
          inQuotes = false;
        }
      }
      else
      {
        cur += c;
      }
    }
    else if(c == '"')
    {
      inQuotes = true;
    }
    else if(c == ',')
    {
      fields.push_back(cur);
      cur.clear();
    }
    else if(c != '\r')
    {
      cur += c;
    }
  }
  fields.push_back(cur);
  return fields;
}

std::optional<double> ParseMs(const std::string& cell)
{
  try
  {
    size_t consumed = 0;
    const double v = std::stod(cell, &consumed);
    if(consumed == 0)
    {
      return std::nullopt;
    }
    return v;
  } catch(const std::exception&)
  {
    return std::nullopt; // "n/a" / blank / non-numeric
  }
}

// A parsed CSV row keyed for merge (filter + type), carrying the ms cells needed to rebuild ratios.
struct ParsedRow
{
  std::string filter;
  std::string type;
  std::string in_dims;
  std::string in_voxels;
  std::optional<double> new_incore_ms;
  std::optional<double> new_ooc_ms;
  std::string notes;
};

Result<std::vector<ParsedRow>> ReadCsv(const std::string& path)
{
  std::ifstream in(path);
  if(!in.is_open())
  {
    return MakeErrorResult<std::vector<ParsedRow>>(-9210, fmt::format("Merge: could not open CSV '{}'", path));
  }
  std::string headerLine;
  if(!std::getline(in, headerLine))
  {
    return MakeErrorResult<std::vector<ParsedRow>>(-9211, fmt::format("Merge: CSV '{}' is empty", path));
  }
  const std::vector<std::string> header = ParseCsvLine(headerLine);
  std::unordered_map<std::string, usize> col;
  for(usize i = 0; i < header.size(); ++i)
  {
    col[header[i]] = i;
  }
  const std::vector<std::string> required = {"filter", "type", "new_incore_ms", "new_ooc_ms"};
  for(const auto& name : required)
  {
    if(col.find(name) == col.end())
    {
      return MakeErrorResult<std::vector<ParsedRow>>(-9212, fmt::format("Merge: CSV '{}' is missing the '{}' column", path, name));
    }
  }
  auto at = [&](const std::vector<std::string>& f, const std::string& name) -> std::string {
    const usize idx = col[name];
    return idx < f.size() ? f[idx] : std::string{};
  };

  std::vector<ParsedRow> rows;
  std::string line;
  while(std::getline(in, line))
  {
    if(line.empty())
    {
      continue;
    }
    const std::vector<std::string> f = ParseCsvLine(line);
    ParsedRow r;
    r.filter = at(f, "filter");
    r.type = at(f, "type");
    r.in_dims = (col.contains("in_dims")) ? at(f, "in_dims") : std::string{};
    r.in_voxels = (col.contains("in_voxels")) ? at(f, "in_voxels") : std::string{};
    r.new_incore_ms = ParseMs(at(f, "new_incore_ms"));
    r.new_ooc_ms = ParseMs(at(f, "new_ooc_ms"));
    r.notes = (col.contains("notes")) ? at(f, "notes") : std::string{};
    rows.push_back(std::move(r));
  }
  return {std::move(rows)};
}
} // namespace

namespace ip_bench
{
Timing RunTimed(const std::function<void()>& exec, int warmup, int repeats)
{
  for(int i = 0; i < warmup; ++i)
  {
    exec();
  }

  std::vector<double> samples;
  samples.reserve(static_cast<usize>(std::max(0, repeats)));
  for(int i = 0; i < repeats; ++i)
  {
    const auto t0 = std::chrono::steady_clock::now();
    exec();
    const auto t1 = std::chrono::steady_clock::now();
    samples.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
  }

  Timing timing;
  timing.repeats = repeats;
  if(samples.empty())
  {
    return timing;
  }
  std::ranges::sort(samples);
  const usize n = samples.size();
  timing.median_ms = (n % 2 == 1) ? samples[n / 2] : 0.5 * (samples[n / 2 - 1] + samples[n / 2]);
  timing.min_ms = samples.front();
  return timing;
}

BenchmarkRow RunFilterBenchmark(const BenchmarkFilterSpec& spec, const SweepOptions& opts)
{
  BenchmarkRow row;
  row.filter = spec.name;

  auto* filterListPtr = Application::Instance()->getFilterList();

  const DataPath geom({"Image Geometry"});
  const std::string cellAmName = "CellData";
  const std::string inArrayName = "Input";
  const std::string outName = "BenchmarkOutput";

  auto addNote = [&](const std::string& s) {
    if(!row.notes.empty())
    {
      row.notes += "; ";
    }
    row.notes += s;
  };

  // --- Build the IN-CORE tiled input ONCE. ---
  DataStructure dsInCore;
  DataPath inputPath;
  {
    const ip_bench::BenchmarkPreferenceSnapshot sentinel(*Application::Instance()->getPreferences(), DataStorageMode::ForceInCore);
    Result<DataPath> r = PrepareBenchmarkInput(dsInCore, spec, geom, cellAmName, inArrayName, opts.target_voxels, opts.min_z_slices, opts.force_2d, DataStorageMode::ForceInCore);
    if(r.invalid())
    {
      addNote("in-core input build failed: " + FirstErrorMessage(r.errors()));
      return row; // Without an input no config can run; the row still lands in the CSV.
    }
    inputPath = std::move(r.value());
  }

  const auto& geomRef = dsInCore.getDataRefAs<ImageGeom>(geom);
  const SizeVec3Type dims = geomRef.getDimensions();
  row.in_dims = fmt::format("{}x{}x{}", dims[0], dims[1], dims[2]);
  row.in_voxels = static_cast<uint64>(dims[0]) * static_cast<uint64>(dims[1]) * static_cast<uint64>(dims[2]);
  row.type = std::string(DataTypeToString(dsInCore.getDataRefAs<IDataArray>(inputPath).getDataType()).view());

  const std::unordered_set<DataObject::IdType> baseInCore = SnapshotIds(dsInCore);

  // --- new-in-core ---
  if(!opts.ooc_only)
  {
    const ip_bench::BenchmarkPreferenceSnapshot sentinel(*Application::Instance()->getPreferences(), DataStorageMode::ForceInCore);
    std::string note;
    row.new_incore_ms = RunConfig(filterListPtr, spec.new_filter_uuid, dsInCore, baseInCore, spec, geom, inputPath, outName, opts.warmup, opts.repeats, opts.projection_axis, note);
    if(!note.empty())
    {
      addNote("new-incore " + note);
    }
  }

  // --- new-OOC: ONLY when the CLI requested it AND an out-of-core backend is actually loaded (self-skip; never
  //     silently claim a number). ---
  if(opts.ooc_requested && data_store_utilities::GetIOCollection().anyManagerFinalizesImport())
  {
    DataStructure dsOoc;
    DataPath oocInput;
    bool built = false;
    {
      const ip_bench::BenchmarkPreferenceSnapshot sentinel(*Application::Instance()->getPreferences(), DataStorageMode::ForceOutOfCore, opts.ooc_threshold);
      Result<DataPath> r = PrepareBenchmarkInput(dsOoc, spec, geom, cellAmName, inArrayName, opts.target_voxels, opts.min_z_slices, opts.force_2d, DataStorageMode::ForceOutOfCore);
      if(r.invalid())
      {
        addNote("ooc input build failed: " + FirstErrorMessage(r.errors()));
      }
      else
      {
        oocInput = std::move(r.value());
        built = true;
      }
    }
    if(built)
    {
      const std::unordered_set<DataObject::IdType> baseOoc = SnapshotIds(dsOoc);
      const ip_bench::BenchmarkPreferenceSnapshot sentinel(*Application::Instance()->getPreferences(), DataStorageMode::ForceOutOfCore, opts.ooc_threshold);
      std::string note;
      row.new_ooc_ms = RunConfig(filterListPtr, spec.new_filter_uuid, dsOoc, baseOoc, spec, geom, oocInput, outName, opts.warmup, opts.repeats, opts.projection_axis, note);
      if(!note.empty())
      {
        addNote("new-ooc " + note);
      }
    }
  }
  else if(opts.ooc_requested)
  {
    addNote("OOC skipped: no out-of-core backend registered");
  }
  else
  {
    addNote("OOC skipped: --mode incore");
  }

  return row;
}

std::vector<BenchmarkRow> RunSweep(const std::vector<const BenchmarkFilterSpec*>& specs, const SweepOptions& opts)
{
  std::vector<BenchmarkRow> rows;
  rows.reserve(specs.size());
  for(const auto* specPtr : specs)
  {
    fmt::print("=== {} ===\n", specPtr->name);
    std::fflush(stdout);
    BenchmarkRow row;
    try
    {
      // RunFilterBenchmark already isolates per-config failures; this guard defends against any unexpected throw so
      // one bad filter can never abort the whole sweep.
      row = RunFilterBenchmark(*specPtr, opts);
    } catch(const std::exception& ex)
    {
      row.filter = specPtr->name;
      row.notes = std::string("unhandled exception: ") + ex.what();
    }
    if(opts.ooc_requested)
    {
      // RunFilterBenchmark owns all per-filter DataStructures, so their stores are gone when it returns. Clear
      // backend caches now so chunks belonging to those dead stores cannot consume memory or bias later sweep rows.
      try
      {
        data_store_utilities::GetIOCollection().shutdownManagers();
      } catch(const std::exception& ex)
      {
        throw std::runtime_error(fmt::format("OOC backend cache cleanup failed after benchmark filter '{}': {}", specPtr->name, ex.what()));
      } catch(...)
      {
        throw std::runtime_error(fmt::format("OOC backend cache cleanup failed after benchmark filter '{}' with an unknown exception", specPtr->name));
      }
    }
    fmt::print("{:<32} type={:<8} dims={:<16} new={:>10} ooc={:>10}{}\n", row.filter, row.type.empty() ? "?" : row.type, row.in_dims.empty() ? "?" : row.in_dims, MsCell(row.new_incore_ms),
               MsCell(row.new_ooc_ms), row.notes.empty() ? "" : ("  [" + row.notes + "]"));
    std::fflush(stdout);
    rows.push_back(std::move(row));
  }
  return rows;
}

Result<> WriteCsv(const std::string& path, const std::vector<BenchmarkRow>& rows)
{
  std::ofstream out(path, std::ios::trunc);
  if(!out.is_open())
  {
    return MakeErrorResult(-9200, fmt::format("Could not open CSV output '{}'", path));
  }
  out << "filter,type,in_dims,in_voxels,new_incore_ms,new_ooc_ms,ooc_vs_incore,notes\n";
  for(const auto& r : rows)
  {
    out << CsvEscape(r.filter) << ',' << CsvEscape(r.type) << ',' << CsvEscape(r.in_dims) << ',' << r.in_voxels << ',' << MsCell(r.new_incore_ms) << ',' << MsCell(r.new_ooc_ms) << ','
        << RatioCell(r.new_ooc_ms, r.new_incore_ms) << ',' << CsvEscape(r.notes) << '\n';
  }
  if(out.fail())
  {
    return MakeErrorResult(-9201, fmt::format("Error while writing CSV output '{}'", path));
  }
  return {};
}

void PrintSummary(const std::vector<BenchmarkRow>& rows)
{
  // --- new-OOC vs new-in-core, worst (largest OOC overhead) first. ---
  fmt::print("\n=== SUMMARY: new-OOC vs new-in-core (worst first) ===\n");
  struct OocTiming
  {
    const BenchmarkRow* row = nullptr;
    float64 ooc_ms = 0.0;
    float64 incore_ms = 0.0;
  };
  std::vector<OocTiming> byOoc;
  for(const auto& r : rows)
  {
    if(r.new_ooc_ms.has_value() && r.new_incore_ms.has_value() && *r.new_incore_ms > 0.0)
    {
      byOoc.push_back({&r, *r.new_ooc_ms, *r.new_incore_ms});
    }
  }
  if(byOoc.empty())
  {
    fmt::print("  (no OOC timings -- run with --mode ooc on a build with an out-of-core backend)\n");
  }
  std::ranges::sort(byOoc, [](const OocTiming& a, const OocTiming& b) { return (a.ooc_ms / a.incore_ms) > (b.ooc_ms / b.incore_ms); });
  for(const OocTiming& timing : byOoc)
  {
    fmt::print("  {:<32} ooc/incore={:6.3f}   (ooc={:.2f} ms, incore={:.2f} ms)\n", timing.row->filter, timing.ooc_ms / timing.incore_ms, timing.ooc_ms, timing.incore_ms);
  }
}

Result<> MergeCsv(const std::string& incoreCsv, const std::string& oocCsv, const std::string& outPath)
{
  Result<std::vector<ParsedRow>> incoreResult = ReadCsv(incoreCsv);
  if(incoreResult.invalid())
  {
    return ConvertResult(std::move(incoreResult));
  }
  Result<std::vector<ParsedRow>> oocResult = ReadCsv(oocCsv);
  if(oocResult.invalid())
  {
    return ConvertResult(std::move(oocResult));
  }
  const std::vector<ParsedRow> incoreRows = incoreResult.value();
  const std::vector<ParsedRow> oocRows = oocResult.value();

  auto key = [](const ParsedRow& r) { return r.filter + "\x1f" + r.type; };

  std::unordered_map<std::string, const ParsedRow*> oocByKey;
  for(const ParsedRow& r : oocRows)
  {
    oocByKey[key(r)] = &r;
  }

  std::vector<BenchmarkRow> merged;
  merged.reserve(incoreRows.size());
  for(const ParsedRow& in : incoreRows)
  {
    BenchmarkRow row;
    row.filter = in.filter;
    row.type = in.type;
    row.in_dims = in.in_dims;
    row.in_voxels = 0;
    try
    {
      row.in_voxels = in.in_voxels.empty() ? 0ULL : std::stoull(in.in_voxels);
    } catch(const std::exception&)
    {
      row.in_voxels = 0;
    }
    row.new_incore_ms = in.new_incore_ms;
    std::string notes = in.notes;

    const auto it = oocByKey.find(key(in));
    if(it != oocByKey.end())
    {
      row.new_ooc_ms = it->second->new_ooc_ms;
      if(!it->second->notes.empty())
      {
        if(!notes.empty())
        {
          notes += "; ";
        }
        notes += it->second->notes;
      }
    }
    else
    {
      if(!notes.empty())
      {
        notes += "; ";
      }
      notes += "no OOC row matched on filter+type";
    }
    row.notes = notes;
    merged.push_back(std::move(row));
  }

  return WriteCsv(outPath, merged);
}
} // namespace ip_bench
