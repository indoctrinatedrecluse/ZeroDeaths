// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "events/event_hub.hpp"
#include "extensions/bookmark_manager.hpp"
#include "extensions/docs_browser.hpp"
#include "extensions/extension_manager.hpp"
#include "extensions/keybind_manager.hpp"
#include "extensions/task_runner.hpp"
#include "extensions/theme_studio.hpp"
#include "extensions/todo_scanner.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"
#include "toolchains/inventory.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {

int gChecks = 0;
int gFailures = 0;

void check(bool cond, const char* msg) {
    ++gChecks;
    if (!cond) {
        std::cerr << "FAIL: " << msg << "\n";
        ++gFailures;
    }
}

bool hasEnabledManifest(const zd::extensions::ExtensionManager& foundry, const char* id) {
    for (const auto& m : foundry.manifests()) {
        if (m.id == id && m.state == zd::extensions::LifecycleState::Enabled) return true;
    }
    return false;
}

} // namespace

int main() {
    using namespace zd::extensions;

    const auto tmpDir = std::filesystem::temp_directory_path() / "zd_batch1_ext_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    zd::events::EventHub pulse;
    zd::toolchains::ToolchainInventory inv;
    ExtensionManager foundry;
    foundry.registerBuiltinManifests();
    zd::resolver::OperationCoordinator coord;
    zd::preservation::PreservationService pres(tmpDir / "history");

    // 1. Tasks Runner
    TaskRunner tasks;
    tasks.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, TaskRunner::kExtensionId), "tasks manifest registered");
    check(tasks.all().size() >= 5, "tasks seeds built-ins");
    auto tkLease = coord.tryAcquire(TaskRunner::kResourceKey, "other", zd::resolver::LeaseMode::ExclusiveWrite);
    TaskEntry customTask{"", "Echo Hi", "echo", {"hi"}, "", "shell", false, false};
    std::string err;
    check(!tasks.upsertTask(customTask, coord, pulse, &err), "task upsert blocked by lease");
    check(coord.release(tkLease), "task lease released");
    check(tasks.upsertTask(customTask, coord, pulse, &err), "task upsert succeeds after release");
    check(tasks.saveToFile(tmpDir / "tasks.json", pres, coord, pulse, &err), "tasks saved atomically");
    TaskRunner tasksLoaded;
    tasksLoaded.seedBuiltins();
    check(tasksLoaded.loadFromFile(tmpDir / "tasks.json", &pulse), "tasks loaded");
    check(!tasksLoaded.filter("Echo Hi").empty(), "loaded tasks contain custom task");

    // 2. Bookmarks
    BookmarkManager bms;
    bms.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, BookmarkManager::kExtensionId), "bookmarks manifest registered");
    bool added = false;
    check(bms.toggle("src/main.cpp", 42, "Entry", coord, pulse, &added, &err) && added, "bookmark added");
    check(bms.saveToFile(tmpDir / "bookmarks.json", pres, coord, pulse, &err), "bookmarks saved");
    BookmarkManager bmsLoaded;
    check(bmsLoaded.loadFromFile(tmpDir / "bookmarks.json", &pulse) && bmsLoaded.all().size() == 1, "bookmarks round-trip");
    check(bms.toggle("src/main.cpp", 42, "", coord, pulse, &added, &err) && !added, "bookmark toggled off");

    // 3. TODO Scanner
    TodoScanner todos;
    todos.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, TodoScanner::kExtensionId), "todos manifest registered");
    const std::string sample = "// TODO: wire cache\nint x = 0;\n/* FIXME: check bounds */\n// BUG: crash here\n";
    auto found = TodoScanner::scanText(sample, "a.cpp", "a.cpp");
    auto sum = TodoScanner::summarize(found);
    check(sum.total == 3 && sum.todoCount == 1 && sum.fixmeCount == 1 && sum.bugCount == 1, "TODO scanner extracts tags");

    // 4. Theme Studio
    ThemeStudio themes;
    themes.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, ThemeStudio::kExtensionId), "themes manifest registered");
    check(themes.presets().size() >= 6, "themes seeds presets");
    check(themes.applyPreset("abyssal_cyan", coord, pulse, &err), "apply theme preset");
    check(themes.saveToFile(tmpDir / "theme.json", pres, coord, pulse, &err), "theme saved");
    ThemeStudio themesLoaded;
    themesLoaded.seedPresets();
    check(themesLoaded.loadFromFile(tmpDir / "theme.json", &pulse) && themesLoaded.active().id == "abyssal_cyan", "theme round-trip");

    // 5. Keybind Remapper
    KeybindManager kbs;
    kbs.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, KeybindManager::kExtensionId), "keybinds manifest registered");
    check(kbs.detectConflicts().empty(), "default keybinds have zero conflicts");
    check(kbs.setChord("zd.build.run", "Ctrl+Shift+P", coord, pulse, &err), "update keybind chord");
    check(kbs.detectConflicts().size() == 1, "duplicate chord conflict detected");
    check(kbs.saveToFile(tmpDir / "keybinds.json", pres, coord, pulse, &err), "keybinds saved");
    KeybindManager kbsLoaded;
    kbsLoaded.seedDefaults();
    check(kbsLoaded.loadFromFile(tmpDir / "keybinds.json", &pulse) &&
              kbsLoaded.chordFor("zd.build.run") == "Ctrl+Shift+P",
          "keybinds round-trip");
    check(kbs.all().size() >= 25, "keybinds seeds expanded shortcut catalog");
    const std::string kbMd = kbs.exportMarkdown();
    check(kbMd.find("# Zero Deaths Keyboard Shortcuts") != std::string::npos &&
              kbMd.find("Ctrl+Shift+K") != std::string::npos &&
              kbMd.find("F1") != std::string::npos,
          "keybinds exports markdown cheatsheet");

    // 6. Searchable Documentation Browser (`zd.docs.browser`)
    DocsBrowser docs;
    docs.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, DocsBrowser::kExtensionId), "docs browser manifest registered");
    check(docs.all().size() >= 20, "docs browser seeds built-in reference topics");
    check(!docs.search("jthread", "Concurrency").empty(), "docs browser finds std::jthread in Concurrency");
    check(docs.search("jthread", "CMake").empty(), "docs browser respects category filter");
    {
        std::ofstream docFile(tmpDir / "README.md");
        docFile << "# Sample Repo\n\nSearchable needle token.\n";
    }
    docs.indexWorkspaceDocs(tmpDir, coord, &pulse);
    check(!docs.search("needle token", "Docs").empty(), "docs browser indexes workspace README.md");

    // Resolve full graph check with all 5 Batch 1 extensions + Docs Browser enabled
    auto plan = foundry.analyzeConflicts(inv);
    check(plan.valid, "Resolve produces conflict-free plan with all Batch 1 + Docs Browser extensions");
    check(pulse.sessionLogEntryCount() >= 10, "Pulse session log received lifecycle & action events from Batch 1 extensions");

    std::filesystem::remove_all(tmpDir, ec);
    std::cout << "[batch1_extensions_tests] " << (gChecks - gFailures) << "/" << gChecks << " passed\n";
    return gFailures == 0 ? 0 : 1;
}
