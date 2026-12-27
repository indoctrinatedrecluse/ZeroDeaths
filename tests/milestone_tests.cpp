// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ai/http_client.hpp"
#include "ai/model_router.hpp"
#include "core/ide_state.hpp"
#include "diff/diff_engine.hpp"
#include "process/ansi_parser.hpp"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>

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

void testAnsiParser() {
    using zd::process::AnsiParser;

    auto plain = AnsiParser::parseLine("hello world");
    check(plain.size() == 1 && plain[0].text == "hello world" && !plain[0].hasColor,
          "plain line parses as single uncolored segment");

    auto colored = AnsiParser::parseLine("\x1b[31merror:\x1b[0m build failed");
    check(colored.size() == 2, "SGR red + reset splits into 2 segments");
    check(colored[0].text == "error:" && colored[0].hasColor, "first segment is colored");
    check(colored[1].text == " build failed" && !colored[1].hasColor, "second segment resets color");

    auto boldGreen = AnsiParser::parseLine("\x1b[1;32mOK\x1b[0m");
    check(boldGreen.size() == 1 && boldGreen[0].bold && boldGreen[0].hasColor,
          "bold + green sets both flags");

    auto trueColor = AnsiParser::parseLine("\x1b[38;2;200;50;65mcrimson\x1b[0m");
    check(trueColor.size() == 1 && trueColor[0].hasColor, "24-bit SGR sets color");
    // ABGR packed: A=0xFF, B=65, G=50, R=200
    check((trueColor[0].rgba & 0xFFu) == 200u, "24-bit R channel matches");
    check(((trueColor[0].rgba >> 8) & 0xFFu) == 50u, "24-bit G channel matches");
    check(((trueColor[0].rgba >> 16) & 0xFFu) == 65u, "24-bit B channel matches");

    auto stripped = AnsiParser::stripEscapes("\x1b]0;Window Title\x07\x1b[2J\x1b[33mwarn\x1b[0m!");
    check(stripped == "warn!", "OSC and non-SGR CSI sequences stripped cleanly");

    auto oscSt = AnsiParser::stripEscapes("\x1b]8;;https://example.com\x1b\\link\x1b]8;;\x1b\\");
    check(oscSt == "link", "OSC terminated by ST stripped cleanly");
}

void testWorkspaceStatePersistence() {
    using zd::core::IdeWorkspaceState;
    namespace fs = std::filesystem;

    IdeWorkspaceState in;
    in.sidebarOpen = false;
    in.bottomOpen = true;
    in.sidebarWidth = 340.5f;
    in.bottomHeight = 260.0f;
    in.activeSidebar = 4;
    in.activeBottom = 2;
    in.activePreset = "win-x64-debug";
    in.selectedTargetId = "ZeroDeaths::@target";
    in.preferLocalAi = true;
    in.debugStopOnEntry = true;
    in.breakpoints.push_back({"src/main.cpp", 42, true, false, "x > 0"});
    in.breakpoints.push_back({"src/ui/ide_shell.cpp", 100, false, false, ""});
    in.watchExpressions = {"counter", "items.size()"};

    zd::ai::ModelRouter router;
    router.setRoute(zd::ai::TaskKind::CompilerDiagnosis, "ollama", "qwen2.5-coder:14b");
    in.modelRouterJson = router.toJson();

    const std::string serialized = IdeWorkspaceState::toJson(in);
    IdeWorkspaceState out;
    check(IdeWorkspaceState::fromJson(serialized, out), "state JSON parses cleanly");
    check(out.sidebarOpen == false && out.bottomOpen == true, "layout open flags round-trip");
    check(out.sidebarWidth == 340.5f && out.bottomHeight == 260.0f, "splitter sizes round-trip");
    check(out.activeSidebar == 4 && out.activeBottom == 2, "active tab indices round-trip");
    check(out.activePreset == "win-x64-debug", "activePreset round-trips");
    check(out.selectedTargetId == "ZeroDeaths::@target", "selectedTargetId round-trips");
    check(out.preferLocalAi && out.debugStopOnEntry, "boolean prefs round-trip");
    check(out.breakpoints.size() == 2 && out.breakpoints[0].line == 42 &&
              out.breakpoints[0].condition == "x > 0" && !out.breakpoints[1].enabled,
          "breakpoints round-trip");
    check(out.watchExpressions.size() == 2 && out.watchExpressions[1] == "items.size()",
          "watch expressions round-trip");
    check(out.modelRouterJson.find("qwen2.5-coder:14b") != std::string::npos,
          "modelRouterJson round-trips");

    IdeWorkspaceState bad;
    check(!IdeWorkspaceState::fromJson("{not valid json", bad), "malformed JSON returns false");

    const fs::path tmpDir = fs::temp_directory_path() / "zd_milestone_state_test";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    const fs::path stateFile = tmpDir / ".zerodeaths" / "state.json";
    check(IdeWorkspaceState::saveToFile(stateFile, in), "saveToFile writes state.json atomically");
    IdeWorkspaceState loaded;
    check(IdeWorkspaceState::loadFromFile(stateFile, loaded), "loadFromFile reads state.json");
    check(loaded.breakpoints.size() == 2 && loaded.activePreset == "win-x64-debug",
          "file round-trip preserves state");
    fs::remove_all(tmpDir, ec);
}

void testAiResponseExtraction() {
    using zd::ai::AiHttpClient;
    using zd::ai::ProviderKind;

    const std::string openai = R"JSON({"choices":[{"message":{"role":"assistant","content":"Use std::jthread."}}]})JSON";
    check(AiHttpClient::extractResponseText(ProviderKind::OpenAiCompatible, openai) == "Use std::jthread.",
          "extracts OpenAI chat completion text");
    check(AiHttpClient::extractResponseText(ProviderKind::Ollama, openai) == "Use std::jthread.",
          "extracts Ollama /v1 chat completion text");
    check(AiHttpClient::extractResponseText(ProviderKind::LlamaCppServer, openai) == "Use std::jthread.",
          "extracts llama.cpp chat completion text");

    const std::string ollamaNative = R"JSON({"response":"Local reply."})JSON";
    check(AiHttpClient::extractResponseText(ProviderKind::Ollama, ollamaNative) == "Local reply.",
          "extracts Ollama native /api/generate response");

    const std::string anthropic = R"JSON({"content":[{"type":"text","text":"First"},{"type":"text","text":"Second"}]})JSON";
    check(AiHttpClient::extractResponseText(ProviderKind::AnthropicCompatible, anthropic) == "First\nSecond",
          "extracts and joins Anthropic text blocks");

    const std::string gemini = R"JSON({"candidates":[{"content":{"parts":[{"text":"Hello "},{"text":"C++20"}]}}]})JSON";
    check(AiHttpClient::extractResponseText(ProviderKind::Gemini, gemini) == "Hello C++20",
          "extracts and joins Gemini parts");

    const std::string raw = "plain non-json text";
    check(AiHttpClient::extractResponseText(ProviderKind::OpenAiCompatible, raw) == raw,
          "non-JSON response falls back to raw body");
    check(AiHttpClient::extractResponseText(ProviderKind::Gemini, "{broken") == "{broken",
          "malformed JSON falls back to raw body");
}

void testDiffmanticV1ActionsParsing() {
    const std::string sample = R"JSON({
      "version": "v1",
      "actions": [
        {
          "action": "update",
          "node": { "tree": "before", "type": "number_literal", "label": "1", "start_byte": 26, "end_byte": 27 },
          "old_value": "1",
          "new_value": "2",
          "dest_node": { "tree": "after", "type": "number_literal", "label": "2", "start_byte": 26, "end_byte": 27 }
        }
      ]
    })JSON";
    const auto entries = zd::diff::DiffEngine::parseDiffmanticJson(sample);
    check(entries.size() == 1, "parses diffm v0.20.0 actions array");
    check(entries[0].nodeType == "number_literal" && entries[0].symbol == "1",
          "extracts nested diffm node type & label");
    check(entries[0].detail == "1 -> 2", "formats old_value -> new_value detail");
}

} // namespace

int main() {
    testAnsiParser();
    testWorkspaceStatePersistence();
    testAiResponseExtraction();
    testDiffmanticV1ActionsParsing();

    std::cout << "[milestone_tests] " << (gChecks - gFailures) << "/" << gChecks << " passed\n";
    return gFailures == 0 ? 0 : 1;
}
