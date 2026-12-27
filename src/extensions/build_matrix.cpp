// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/build_matrix.hpp"

#include "extensions/batch7_common.hpp"
#include "util/win_proc.hpp"

#include "json.hpp"

#include <algorithm>
#include <chrono>
#include <sstream>

namespace zd::extensions {

namespace {

using namespace batch7;

std::string joinArgs(const std::vector<std::string>& args) {
    std::string out;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (i > 0) out += " ";
        const bool needsQuote = args[i].find(' ') != std::string::npos ||
                               args[i].find('"') != std::string::npos;
        if (needsQuote) {
            out += "\"";
            for (char c : args[i]) {
                if (c == '"') out += "\\\"";
                else out.push_back(c);
            }
            out += "\"";
        } else {
            out += args[i];
        }
    }
    return out;
}

std::string sanitizeCellDir(const std::string& name) {
    std::string out = "cell_";
    for (char c : name) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.') {
            out.push_back(c);
        } else {
            out.push_back('_');
        }
    }
    if (out.size() > 80) out.resize(80);
    return out;
}

std::string outputTail(const std::string& stdoutText, const std::string& stderrText,
                       std::size_t maxBytes = 1600) {
    std::string combined = stdoutText;
    if (!stderrText.empty()) {
        if (!combined.empty()) combined += "\n";
        combined += stderrText;
    }
    if (combined.size() > maxBytes) combined = combined.substr(combined.size() - maxBytes);
    return combined;
}

std::string firstLine(const std::string& text) {
    for (const auto& l : splitLines(text)) {
        const std::string t = trimCopy(l);
        if (!t.empty()) return t.size() > 180 ? t.substr(0, 180) : t;
    }
    return {};
}

} // namespace

void BuildMatrixDashboard::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Build & Toolchain Matrix Dashboard";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"workspace.read", "workspace.write", "process.spawn", "diagnostics.publish",
                      "ui.canvas"};
    m.requiresExtensions = {{"zd.tasks.runner", "", true, true}, {"zd.build.cmake", "", true, true}};
    m.provides = {"ui.build_matrix", "build.matrix_dashboard"};
    m.ownsTargets = {"build_matrix_panel"};
    m.priority = 56;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));
    emitInfo(pulse, kPulseSource, "BUILD_MATRIX_READY", "Build Matrix Dashboard loaded",
             {"open_build_matrix", "inspect_extensions"});
}

std::vector<BuildMatrixPreset> BuildMatrixDashboard::defaultPresets() {
    return {
        {"Debug-Clang-ASan", "clang++", "Debug", "asan", {}},
        {"Release-Clang", "clang++", "Release", "none", {}},
        {"Debug-GCC-UBSan", "g++", "Debug", "ubsan", {}},
        {"Release-GCC", "g++", "Release", "none", {}},
    };
}

std::string BuildMatrixDashboard::sanitizerFlags(const std::string& sanitizer) {
    static const char* kFramePointer = " -fno-omit-frame-pointer";
    if (sanitizer == "asan") return std::string("-fsanitize=address") + kFramePointer;
    if (sanitizer == "ubsan") return std::string("-fsanitize=undefined") + kFramePointer;
    if (sanitizer == "tsan") return std::string("-fsanitize=thread") + kFramePointer;
    if (sanitizer == "asan+ubsan") return std::string("-fsanitize=address,undefined") + kFramePointer;
    return {};
}

std::string BuildMatrixDashboard::presetSignature(const BuildMatrixPreset& preset) {
    const std::string key = toLowerCopy(preset.name) + "|" + toLowerCopy(preset.compiler) + "|" +
                            toLowerCopy(preset.buildType) + "|" + toLowerCopy(preset.sanitizer) +
                            "|" + joinArgs(preset.cmakeArgs);
    return hex64(fnv1a64(key));
}

std::vector<std::string> BuildMatrixDashboard::composeConfigureArgs(
    const BuildMatrixPreset& preset, const std::filesystem::path& sourceDir,
    const std::filesystem::path& buildDir) {
    std::vector<std::string> args;
    args.push_back("-S");
    args.push_back(sourceDir.string());
    args.push_back("-B");
    args.push_back(buildDir.string());
    const std::string buildType = preset.buildType.empty() ? "Debug" : preset.buildType;
    args.push_back("-DCMAKE_BUILD_TYPE=" + buildType);
    if (!preset.compiler.empty()) {
        args.push_back("-DCMAKE_CXX_COMPILER=" + preset.compiler);
    }
    const std::string flags = sanitizerFlags(toLowerCopy(preset.sanitizer));
    if (!flags.empty()) {
        args.push_back("-DCMAKE_CXX_FLAGS=" + flags);
        args.push_back("-DCMAKE_EXE_LINKER_FLAGS=" + flags);
        args.push_back("-DCMAKE_SHARED_LINKER_FLAGS=" + flags);
    }
    for (const auto& extra : preset.cmakeArgs) args.push_back(extra);
    return args;
}

std::string BuildMatrixDashboard::toJson(const BuildMatrixReport& report) {
    nlohmann::json doc;
    doc["version"] = 1;
    doc["summary"] = {{"passed", report.passed},
                      {"failed", report.failed},
                      {"skipped", report.skipped},
                      {"totalDurationMs", report.totalDurationMs}};
    nlohmann::json cells = nlohmann::json::array();
    for (const auto& c : report.cells) {
        cells.push_back({{"preset", c.presetName},
                         {"ok", c.ok},
                         {"started", c.started},
                         {"skipped", c.skipped},
                         {"timedOut", c.timedOut},
                         {"exitCode", c.exitCode},
                         {"durationMs", c.durationMs},
                         {"commandLine", c.commandLine},
                         {"error", c.error},
                         {"outputTail", c.outputTail}});
    }
    doc["cells"] = std::move(cells);
    return doc.dump(2) + "\n";
}

BuildMatrixReport BuildMatrixDashboard::runMatrix(const BuildMatrixRunRequest& request,
                                                  zd::resolver::OperationCoordinator& coordinator,
                                                  zd::events::EventHub* pulse) const {
    BuildMatrixReport report;
    const auto& presets = request.presets.empty() ? defaultPresets() : request.presets;
    std::error_code ec;
    if (request.workspace.empty() || !std::filesystem::is_directory(request.workspace, ec)) {
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "BUILD_MATRIX_RUN_FAILED",
                  "Build matrix workspace is invalid",
                  "Configure a valid workspace directory before running the build matrix.", {}, 0,
                  {"open_build_matrix"}, "ext.build_matrix.invalid_workspace");
        return report;
    }
    const long long ttlSeconds =
        std::max(120LL, static_cast<long long>(presets.size()) *
                            static_cast<long long>(std::max<unsigned long>(1UL, request.cellTimeoutMs / 1000UL)) +
                            120LL);
    const auto lease = coordinator.tryAcquire("ext:build_matrix:run", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite,
                                              std::chrono::seconds(ttlSeconds));
    if (!lease.valid()) {
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "BUILD_MATRIX_BUSY",
                  "Build matrix is already running",
                  "Another build matrix run holds the exclusive build lease.", {}, 0,
                  {"open_build_matrix"}, "ext.build_matrix.busy");
        return report;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    const auto startedAt = std::chrono::steady_clock::now();
    const auto buildRoot = request.buildRoot.empty() ? (request.workspace / "build" / "matrix")
                                                     : request.buildRoot;
    const auto cmake = findTool("cmake");
    if (!cmake && !request.dryRun) {
        guard.releaseNow();
        for (const auto& preset : presets) {
            BuildMatrixCellResult cell;
            cell.presetName = preset.name;
            cell.skipped = true;
            cell.error = "cmake executable not found on PATH.";
            report.cells.push_back(std::move(cell));
            ++report.skipped;
        }
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "BUILD_MATRIX_CMAKE_MISSING", "CMake executable not found for build matrix",
                  "Install cmake and ensure it is on PATH to run matrix builds.", {}, 0,
                  {"open_build_matrix", "inspect_toolchain"}, "ext.build_matrix.cmake.missing");
        return report;
    }
    if (!request.dryRun) std::filesystem::create_directories(buildRoot, ec);
    const int jobs = std::max(1, request.parallelJobs);
    const unsigned long cellTimeout = std::max(1000UL, request.cellTimeoutMs);
    std::string firstFailure;

    for (std::size_t idx = 0; idx < presets.size(); ++idx) {
        const auto& preset = presets[idx];
        BuildMatrixCellResult cell;
        cell.presetName = preset.name.empty() ? ("preset-" + std::to_string(idx + 1)) : preset.name;
        const auto cellStart = std::chrono::steady_clock::now();
        const std::string dirName = sanitizeCellDir(cell.presetName + "-" +
                                                    (preset.buildType.empty() ? "Debug" : preset.buildType) +
                                                    "-" + toLowerCopy(preset.sanitizer));
        const auto buildDir = buildRoot / dirName;
        const auto configureArgs = composeConfigureArgs(preset, request.workspace, buildDir);
        const std::string configurePreview = "cmake " + joinArgs(configureArgs);
        if (request.dryRun) {
            cell.skipped = true;
            cell.commandLine = configurePreview;
            report.cells.push_back(std::move(cell));
            ++report.skipped;
            continue;
        }
        if (!preset.compiler.empty()) {
            const auto compiler = findTool(preset.compiler);
            if (!compiler) {
                cell.error = "Compiler not found: " + preset.compiler;
                cell.durationMs = static_cast<double>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - cellStart)
                        .count());
                report.cells.push_back(cell);
                ++report.failed;
                if (firstFailure.empty()) firstFailure = cell.presetName + ": " + cell.error;
                emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                          "BUILD_MATRIX_CELL_FAILED", "Build matrix cell failed: " + cell.presetName,
                          cell.error, genericPath(request.workspace / "CMakeLists.txt"), 1,
                          {"open_build_matrix", "inspect_toolchain"},
                          std::string(kPulseSource) + ".cell." + presetSignature(preset));
                continue;
            }
        }
        const auto cfg = zd::util::runProcessCapture(cmake->string(), configureArgs,
                                                     request.workspace, cellTimeout,
                                                     4u * 1024u * 1024u);
        cell.started = cfg.started;
        cell.timedOut = cfg.timedOut;
        cell.exitCode = cfg.exitCode;
        cell.commandLine = configurePreview;
        cell.outputTail = outputTail(cfg.stdoutText, cfg.stderrText);
        if (!cfg.started || cfg.timedOut || cfg.exitCode != 0) {
            if (!cfg.started) cell.error = "CMake configure failed to start.";
            else if (cfg.timedOut) cell.error = "CMake configure timed out after " +
                                                std::to_string(cellTimeout) + " ms.";
            else {
                const std::string line = firstLine(cell.outputTail);
                cell.error = "CMake configure failed (exit " + std::to_string(cfg.exitCode) + ")" +
                             (line.empty() ? "." : ": " + line);
            }
        } else {
            std::vector<std::string> buildArgs = {"--build", buildDir.string(), "--config",
                                                  preset.buildType.empty() ? "Debug" : preset.buildType,
                                                  "--parallel", std::to_string(jobs)};
            const std::string buildPreview = "cmake " + joinArgs(buildArgs);
            const auto bld = zd::util::runProcessCapture(cmake->string(), buildArgs,
                                                         request.workspace, cellTimeout,
                                                         4u * 1024u * 1024u);
            cell.started = cell.started && bld.started;
            cell.timedOut = bld.timedOut;
            cell.exitCode = bld.exitCode;
            cell.commandLine = configurePreview + "\n" + buildPreview;
            const std::string buildTail = outputTail(bld.stdoutText, bld.stderrText);
            if (!buildTail.empty()) {
                if (!cell.outputTail.empty()) cell.outputTail += "\n";
                cell.outputTail += buildTail;
            }
            if (cell.outputTail.size() > 3200) {
                cell.outputTail = cell.outputTail.substr(cell.outputTail.size() - 3200);
            }
            if (!bld.started || bld.timedOut || bld.exitCode != 0) {
                if (!bld.started) cell.error = "CMake build failed to start.";
                else if (bld.timedOut) cell.error = "CMake build timed out after " +
                                                    std::to_string(cellTimeout) + " ms.";
                else {
                    const std::string line = firstLine(buildTail);
                    cell.error = "CMake build failed (exit " + std::to_string(bld.exitCode) + ")" +
                                 (line.empty() ? "." : ": " + line);
                }
            } else {
                cell.ok = true;
            }
        }
        cell.durationMs = static_cast<double>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - cellStart)
                .count());
        if (cell.ok) {
            ++report.passed;
        } else {
            ++report.failed;
            if (firstFailure.empty()) firstFailure = cell.presetName + ": " + cell.error;
            emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                      "BUILD_MATRIX_CELL_FAILED", "Build matrix cell failed: " + cell.presetName,
                      cell.error, genericPath(request.workspace / "CMakeLists.txt"), 1,
                      {"open_build_matrix", "inspect_toolchain"},
                      std::string(kPulseSource) + ".cell." + presetSignature(preset));
        }
        report.cells.push_back(std::move(cell));
    }
    report.totalDurationMs = static_cast<double>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - startedAt)
            .count());
    guard.releaseNow();

    if (report.failed > 0) {
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "BUILD_MATRIX_FAILED",
                  "Build matrix completed with failures",
                  std::to_string(report.passed) + " passed, " + std::to_string(report.failed) +
                      " failed, " + std::to_string(report.skipped) + " skipped. " + firstFailure,
                  genericPath(request.workspace / "CMakeLists.txt"), 1,
                  {"open_build_matrix", "inspect_toolchain"},
                  std::string(kPulseSource) + ".failed");
    } else if (report.skipped > 0 && report.passed == 0) {
        emitInfo(pulse, kPulseSource, "BUILD_MATRIX_DRYRUN",
                 "Build matrix dry run planned " + std::to_string(report.cells.size()) + " cell(s)",
                 {"open_build_matrix"});
    } else {
        if (pulse) {
            pulse->resolveByCodePrefix("BUILD_MATRIX_CELL_FAILED");
            pulse->resolveByCodePrefix("BUILD_MATRIX_FAILED");
            pulse->resolveByCodePrefix("BUILD_MATRIX_CMAKE_MISSING");
        }
        emitInfo(pulse, kPulseSource, "BUILD_MATRIX_OK",
                 "Build matrix passed: " + std::to_string(report.passed) + " cell(s) in " +
                     std::to_string(static_cast<long long>(report.totalDurationMs)) + " ms",
                 {"open_build_matrix"});
    }
    return report;
}

bool BuildMatrixDashboard::exportReport(const std::filesystem::path& path,
                                        const BuildMatrixReport& report,
                                        zd::preservation::PreservationService& preservation,
                                        zd::resolver::OperationCoordinator& coordinator,
                                        zd::events::EventHub* pulse,
                                        std::string* errorOut) const {
    const auto lease = coordinator.tryAcquire("ext:build_matrix:export", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite,
                                              std::chrono::seconds(30));
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Build matrix report store is locked by another operation.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "BUILD_MATRIX_EXPORT_BUSY", "Build matrix export busy", *errorOut, {}, 0,
                  {"open_build_matrix"}, "ext.build_matrix.export.busy");
        return false;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    const auto saved = preservation.atomicSave(path, toJson(report), "build_matrix_report");
    guard.releaseNow();
    if (!saved.ok) {
        if (errorOut) *errorOut = saved.error;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Error,
                  "BUILD_MATRIX_EXPORT_FAILED", "Failed to export build matrix report", saved.error,
                  genericPath(path), 1, {"open_build_matrix"},
                  "ext.build_matrix.export.failed");
        return false;
    }
    emitInfo(pulse, kPulseSource, "BUILD_MATRIX_EXPORTED",
             "Build matrix report exported: " + genericPath(path), {"open_build_matrix"});
    return true;
}

void BuildMatrixDashboard::cancelActive(zd::resolver::OperationCoordinator& coordinator,
                                        zd::events::EventHub* pulse) {
    coordinator.cancelOwner(kExtensionId);
    emitInfo(pulse, kPulseSource, "BUILD_MATRIX_CANCELLED", "Build matrix leases cancelled",
             {"open_build_matrix"});
}

} // namespace zd::extensions
