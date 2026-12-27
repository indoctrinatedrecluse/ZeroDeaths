// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/snippet_manager.hpp"

#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace zd::extensions {

namespace {

using json = nlohmann::json;

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

void emitPulse(zd::events::EventHub* pulse,
               zd::events::EventSeverity sev,
               const std::string& code,
               const std::string& title,
               const std::string& msg) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.snippets";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = msg;
    ev.actions = {"inspect_extensions"};
    pulse->publish(std::move(ev));
}

} // namespace

void SnippetManager::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest manifest;
    manifest.id = kExtensionId;
    manifest.displayName = "Snippet Manager";
    manifest.version = "1.0.0";
    manifest.kind = ExtensionKind::IdeFeature;
    manifest.capabilities = {"editor.insert", "storage.snippets.read", "storage.snippets.write"};
    manifest.provides = {"editor.snippets"};
    manifest.ownsTargets = {"snippet_provider"};
    manifest.priority = 62;
    manifest.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(manifest));

    seedBuiltins();
    emitPulse(pulse, zd::events::EventSeverity::Info, "SNIPPETS_READY",
              "Snippet Manager loaded (" + std::to_string(snippets_.size()) + " built-in)",
              "Registered zd.editor.snippets with Foundry, Resolve, and Pulse.");
}

void SnippetManager::seedBuiltins() {
    snippets_ = {
        {"cpp.main", "C++20 Main", "main", "cpp", "Standard C++20 program entrypoint",
         "#include <iostream>\n\nint main(int argc, char** argv) {\n    (void)argc;\n    (void)argv;\n    std::cout << \"Hello, Zero Deaths!\\n\";\n    return 0;\n}\n", true},
        {"cpp.class", "C++ Class (Header)", "class", "cpp", "Modern C++ class with pragma once",
         "#pragma once\n\nclass MyClass {\n  public:\n    MyClass() = default;\n    ~MyClass() = default;\n\n    MyClass(const MyClass&) = delete;\n    MyClass& operator=(const MyClass&) = delete;\n    MyClass(MyClass&&) noexcept = default;\n    MyClass& operator=(MyClass&&) noexcept = default;\n};\n", true},
        {"cpp.struct", "C++ Struct", "struct", "cpp", "Aggregate struct definition",
         "struct MyData {\n    int id = 0;\n    std::string name;\n};\n", true},
        {"cpp.enum_class", "Enum Class", "enum", "cpp", "Scoped enum class",
         "enum class Status {\n    Ok,\n    Warning,\n    Error\n};\n", true},
        {"cpp.namespace", "Namespace Block", "ns", "cpp", "Named namespace block",
         "namespace zd {\n\n} // namespace zd\n", true},
        {"cpp.for_range", "Range-based For", "forr", "cpp", "Const-ref range loop",
         "for (const auto& item : container) {\n    \n}\n", true},
        {"cpp.for_idx", "Index For Loop", "fori", "cpp", "size_t indexed loop",
         "for (std::size_t i = 0; i < count; ++i) {\n    \n}\n", true},
        {"cpp.lambda", "Lambda Expression", "lam", "cpp", "Generic/capturing lambda",
         "auto fn = [&](const auto& x) {\n    return x;\n};\n", true},
        {"cpp.unique_ptr", "Unique Pointer", "uptr", "cpp", "std::make_unique allocation",
         "auto ptr = std::make_unique<MyType>();\n", true},
        {"cpp.shared_ptr", "Shared Pointer", "sptr", "cpp", "std::make_shared allocation",
         "auto ptr = std::make_shared<MyType>();\n", true},
        {"cpp.jthread", "std::jthread Worker", "jth", "cpp", "RAII stop-token worker thread",
         "std::jthread worker([](std::stop_token st) {\n    while (!st.stop_requested()) {\n        \n    }\n});\n", true},
        {"cpp.lock_guard", "Mutex Lock Guard", "lock", "cpp", "Scoped mutex lock",
         "{\n    std::lock_guard<std::mutex> lock(mutex_);\n    \n}\n", true},
        {"cpp.try_catch", "Try / Catch", "try", "cpp", "Standard exception handler",
         "try {\n    \n} catch (const std::exception& ex) {\n    std::cerr << ex.what() << '\\n';\n}\n", true},
        {"cpp.raii_guard", "Scope Exit RAII Guard", "raii", "cpp", "Lightweight scope cleanup guard",
         "struct ScopeGuard {\n    std::function<void()> fn;\n    ~ScopeGuard() { if (fn) fn(); }\n};\n", true},
        {"cpp.template_fn", "Template Function", "tmpl", "cpp", "Constrained C++20 function template",
         "template <typename T>\nT clampValue(const T& v, const T& lo, const T& hi) {\n    return (v < lo) ? lo : (v > hi) ? hi : v;\n}\n", true},
        {"cpp.concept", "C++20 Concept", "con", "cpp", "Named C++20 concept definition",
         "template <typename T>\nconcept Printable = requires(std::ostream& os, const T& v) {\n    { os << v } -> std::same_as<std::ostream&>;\n};\n", true},
        {"cpp.gtest", "GoogleTest Case", "test", "cpp", "Unit test skeleton",
         "TEST(SuiteName, CaseName) {\n    EXPECT_EQ(1 + 1, 2);\n}\n", true},
        {"cpp.doxygen", "Doxygen Doc Block", "doc", "cpp", "API documentation comment",
         "/**\n * @brief Short summary.\n * @param arg Input value.\n * @return Result value.\n */\n", true},
        {"c.header_guard", "C Header Guard", "guard", "c", "Traditional #ifndef header guard",
         "#ifndef MY_HEADER_H\n#define MY_HEADER_H\n\n#ifdef __cplusplus\nextern \"C\" {\n#endif\n\n#ifdef __cplusplus\n}\n#endif\n\n#endif /* MY_HEADER_H */\n", true},
        {"cmake.project", "CMake C++20 Project", "cmproj", "cmake", "Minimal CMake 3.21+ C++20 setup",
         "cmake_minimum_required(VERSION 3.21)\nproject(MyApp LANGUAGES CXX)\n\nset(CMAKE_CXX_STANDARD 20)\nset(CMAKE_CXX_STANDARD_REQUIRED ON)\n\nadd_executable(MyApp src/main.cpp)\n", true},
        {"cmake.lib", "CMake Static Library", "cmlib", "cmake", "Static library target with includes",
         "add_library(my_lib STATIC\n  src/my_lib.cpp\n)\ntarget_include_directories(my_lib PUBLIC\n  \"${CMAKE_CURRENT_SOURCE_DIR}/src\"\n)\n", true},
        {"cmake.test", "CMake CTest Target", "cmtest", "cmake", "Register CTest executable",
         "enable_testing()\nadd_executable(my_tests tests/my_tests.cpp)\ntarget_link_libraries(my_tests PRIVATE my_lib)\nadd_test(NAME my_tests COMMAND my_tests)\n", true},
        {"rust.fn", "Rust Function", "fn", "rust", "Function returning Result",
         "fn process(input: &str) -> Result<String, Box<dyn std::error::Error>> {\n    Ok(input.to_string())\n}\n", true},
        {"rust.struct", "Rust Struct + Impl", "struct", "rust", "Derive struct with constructor",
         "#[derive(Debug, Clone)]\npub struct Item {\n    pub name: String,\n}\n\nimpl Item {\n    pub fn new(name: impl Into<String>) -> Self {\n        Self { name: name.into() }\n    }\n}\n", true},
        {"rust.test", "Rust Unit Test", "test", "rust", "Test module entry",
         "#[cfg(test)]\nmod tests {\n    use super::*;\n\n    #[test]\n    fn works() {\n        assert_eq!(2 + 2, 4);\n    }\n}\n", true},
        {"gen.proprietary", "Proprietary License Header", "license", "general", "Zero Deaths license banner",
         "// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.\n// Proprietary — see LICENSE file.\n", true},
    };
}

std::vector<SnippetEntry> SnippetManager::filter(const std::string& query, const std::string& language) const {
    const std::string q = toLower(query);
    const std::string lang = toLower(language);
    std::vector<SnippetEntry> out;
    for (const auto& s : snippets_) {
        if (!lang.empty() && lang != "all" && toLower(s.language) != lang) continue;
        if (!q.empty()) {
            const std::string hay = toLower(s.title + " " + s.prefix + " " + s.description + " " + s.language);
            if (hay.find(q) == std::string::npos) continue;
        }
        out.push_back(s);
    }
    return out;
}

bool SnippetManager::upsertUserSnippet(SnippetEntry entry,
                                       zd::resolver::OperationCoordinator& coordinator,
                                       zd::events::EventHub& pulse,
                                       std::string* errorOut) {
    if (entry.title.empty() || entry.body.empty()) {
        if (errorOut) *errorOut = "Snippet title and body are required";
        return false;
    }
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        const std::string err = "Snippet store is currently leased by another operation";
        if (errorOut) *errorOut = err;
        emitPulse(&pulse, zd::events::EventSeverity::Warning, "SNIPPETS_LEASE_BUSY", err, err);
        return false;
    }

    if (entry.id.empty()) {
        entry.id = "user." + toLower(entry.language.empty() ? "general" : entry.language) + "." +
                   std::to_string(snippets_.size() + 1);
        for (char& ch : entry.prefix) {
            if (ch == ' ') ch = '_';
        }
    }
    entry.builtin = false;

    bool replaced = false;
    for (auto& existing : snippets_) {
        if (existing.id == entry.id) {
            existing = entry;
            replaced = true;
            break;
        }
    }
    if (!replaced) snippets_.push_back(entry);

    coordinator.release(lease);
    emitPulse(&pulse, zd::events::EventSeverity::Success,
              replaced ? "SNIPPET_UPDATED" : "SNIPPET_CREATED",
              std::string(replaced ? "Updated snippet: " : "Created snippet: ") + entry.title,
              entry.description);
    return true;
}

bool SnippetManager::removeSnippet(const std::string& id,
                                   zd::resolver::OperationCoordinator& coordinator,
                                   zd::events::EventHub& pulse,
                                   std::string* errorOut) {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Snippet store leased";
        return false;
    }
    auto it = std::find_if(snippets_.begin(), snippets_.end(),
                           [&](const SnippetEntry& s) { return s.id == id; });
    if (it == snippets_.end()) {
        coordinator.release(lease);
        if (errorOut) *errorOut = "Snippet not found: " + id;
        return false;
    }
    const std::string title = it->title;
    snippets_.erase(it);
    coordinator.release(lease);
    emitPulse(&pulse, zd::events::EventSeverity::Info, "SNIPPET_REMOVED",
              "Removed snippet: " + title, id);
    return true;
}

std::string SnippetManager::toJson(const std::vector<SnippetEntry>& items) {
    json arr = json::array();
    for (const auto& s : items) {
        if (s.builtin) continue;
        arr.push_back({
            {"id", s.id},
            {"title", s.title},
            {"prefix", s.prefix},
            {"language", s.language},
            {"description", s.description},
            {"body", s.body},
        });
    }
    return json({{"version", 1}, {"snippets", arr}}).dump(2);
}

bool SnippetManager::fromJson(const std::string& jsonText, std::vector<SnippetEntry>& out) {
    json doc = json::parse(jsonText, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) return false;
    if (!doc.contains("snippets") || !doc["snippets"].is_array()) return false;
    out.clear();
    for (const auto& item : doc["snippets"]) {
        if (!item.is_object()) continue;
        SnippetEntry s;
        s.id = item.value("id", std::string{});
        s.title = item.value("title", std::string{});
        s.prefix = item.value("prefix", std::string{});
        s.language = item.value("language", std::string{"general"});
        s.description = item.value("description", std::string{});
        s.body = item.value("body", std::string{});
        s.builtin = false;
        if (!s.title.empty() && !s.body.empty()) out.push_back(std::move(s));
    }
    return true;
}

bool SnippetManager::loadFromFile(const std::filesystem::path& filePath,
                                  zd::events::EventHub* pulse) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    std::vector<SnippetEntry> loaded;
    if (!fromJson(ss.str(), loaded)) {
        emitPulse(pulse, zd::events::EventSeverity::Warning, "SNIPPETS_LOAD_FAILED",
                  "Failed to parse snippets.json", filePath.string());
        return false;
    }
    for (auto& s : loaded) {
        auto it = std::find_if(snippets_.begin(), snippets_.end(),
                               [&](const SnippetEntry& e) { return e.id == s.id; });
        if (it != snippets_.end()) *it = std::move(s);
        else snippets_.push_back(std::move(s));
    }
    emitPulse(pulse, zd::events::EventSeverity::Info, "SNIPPETS_LOADED",
              "Loaded " + std::to_string(loaded.size()) + " user snippet(s)",
              filePath.string());
    return true;
}

bool SnippetManager::saveToFile(const std::filesystem::path& filePath,
                                zd::preservation::PreservationService& preservation,
                                zd::resolver::OperationCoordinator& coordinator,
                                zd::events::EventHub& pulse,
                                std::string* errorOut) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Snippet store leased";
        return false;
    }
    auto sr = preservation.atomicSave(filePath, toJson(snippets_), "snippets-save");
    coordinator.release(lease);
    if (!sr.ok) {
        if (errorOut) *errorOut = sr.error;
        emitPulse(&pulse, zd::events::EventSeverity::Error, "SNIPPETS_SAVE_FAILED",
                  "Failed to save snippets.json", sr.error);
        return false;
    }
    return true;
}

} // namespace zd::extensions
