#include <chrono>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "EditorApp.hpp"
#include "mario/core/LevelStore.hpp"
#include "mario/editor/CommandLine.hpp"
#include "mario/editor/EditorSession.hpp"
#include "mario/editor/INetworkPlaySession.hpp"
#include "mario/editor/NetworkScenarios.hpp"

int main(int argc, char** argv) {
    using namespace mario;
    std::vector<std::string> args(argv + 1, argv + argc);
    const auto command = editor::parseCommandLine(args, MARIO_DEFAULT_PROJECT_ROOT);
    if (!command) {
        std::cerr << editor::commandLineUsage() << '\n';
        return 2;
    }

    const core::ProjectPaths paths{command->projectRoot};
    try {
        if (command->mode != editor::CommandMode::Editor) {
            core::FileLevelStore store{paths};
            const core::Level level = store.load();
            editor::ScenarioOptions options;
            options.idle = [] { std::this_thread::sleep_for(std::chrono::milliseconds(1)); };
            const auto factory = [] { return editor::createDefaultNetworkPlaySession(); };
            const auto result = command->mode == editor::CommandMode::NetworkSmoke
                                    ? editor::runLoopbackScenario(level, factory, options)
                                    : editor::runTwoPlayerScenario(level, factory, options);
            (result.passed ? std::cout : std::cerr) << result.message << '\n';
            return result.passed ? 0 : 1;
        }

        editor::EditorApp app{std::make_unique<editor::EditorSession>(std::make_unique<core::FileLevelStore>(paths),
                                                                      editor::createDefaultNetworkPlaySession()),
                              command->options};
        return app.run();
    } catch (const std::exception& error) {
        std::cerr << "Mario editor error: " << error.what() << '\n';
        return 1;
    }
}
