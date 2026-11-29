#include "mario/editor/CommandLine.hpp"

#include <exception>
#include <utility>

namespace mario::editor {

std::optional<std::uint16_t> parsePort(const std::string& text) {
    try {
        std::size_t consumed = 0;
        const int value = std::stoi(text, &consumed);
        if (consumed != text.size() || value < 1 || value > 65535) {
            return std::nullopt;
        }
        return static_cast<std::uint16_t>(value);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::optional<CommandLine> parseCommandLine(
    const std::vector<std::string>& arguments,
    std::filesystem::path defaultProjectRoot) {
    CommandLine result;
    result.projectRoot = std::move(defaultProjectRoot);
    auto& options = result.options;
    bool smoke = false;

    for (std::size_t index = 0; index < arguments.size(); ++index) {
        const auto& argument = arguments[index];
        const bool hasNext = index + 1 < arguments.size();
        if (argument == "--project" && hasNext) {
            result.projectRoot = arguments[++index];
        } else if (argument == "--smoke-test") {
            smoke = true;
        } else if (argument == "--network-smoke-test") {
            result.mode = CommandMode::NetworkSmoke;
        } else if (argument == "--two-player-smoke-test") {
            result.mode = CommandMode::TwoPlayerSmoke;
        } else if (argument == "--host") {
            options.autoPlay = AutoPlayMode::Host;
            if (hasNext && !arguments[index + 1].empty() && arguments[index + 1][0] != '-') {
                const auto port = parsePort(arguments[++index]);
                if (!port) {
                    return std::nullopt;
                }
                options.port = *port;
            }
        } else if (argument == "--join" && hasNext) {
            options.autoPlay = AutoPlayMode::Join;
            const auto& target = arguments[++index];
            const auto colon = target.rfind(':');
            options.joinHost = colon == std::string::npos ? target : target.substr(0, colon);
            if (colon != std::string::npos) {
                const auto port = parsePort(target.substr(colon + 1));
                if (!port) {
                    return std::nullopt;
                }
                options.port = *port;
            }
            if (options.joinHost.empty()) {
                return std::nullopt;
            }
        } else {
            return std::nullopt;
        }
    }

    if (smoke) {
        options.frameLimit = 3;
        options.persistLevelOnExit = false;
        options.persistImGuiLayout = false;
    }
    if (options.autoPlay == AutoPlayMode::Join) {
        // A joining editor must not overwrite the host's level file on exit.
        options.persistLevelOnExit = false;
        options.windowTitle = "Mario C++ Editor - Client";
    } else if (options.autoPlay == AutoPlayMode::Host) {
        options.windowTitle = "Mario C++ Editor - Host";
    }
    return result;
}

const char* commandLineUsage() noexcept {
    return "Usage: mario_editor [--project <repository-root>] [--smoke-test]\n"
           "                    [--network-smoke-test] [--two-player-smoke-test]\n"
           "                    [--host [port]] [--join <address>[:port]]\n"
           "  --host  start as the server (default port 7777)\n"
           "  --join  connect as a client (default port 7777)\n";
}

} // namespace mario::editor
