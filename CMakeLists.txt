cmake_minimum_required(VERSION 3.24)
project(Canalis VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_AUTOMOC ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Test)
qt_standard_project_setup(REQUIRES 6.8)

find_package(md4c REQUIRED)
option(CANALIS_HIGHLIGHTING "Highlight code blocks with KSyntaxHighlighting (KF6)" ON)
if(CANALIS_HIGHLIGHTING)
    find_package(KF6SyntaxHighlighting QUIET)
endif()

option(CANALIS_WERROR "Treat warnings in Canalis code as errors" ON)

# Warnings for our own targets only.
function(canalis_warnings target)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor
                                             -Woverloaded-virtual -Wcast-align -Wnull-dereference)
    if(CANALIS_WERROR)
        target_compile_options(${target} PRIVATE -Werror)
    endif()
    target_compile_definitions(${target} PRIVATE QT_NO_CAST_FROM_ASCII QT_NO_CAST_TO_ASCII
                                                 QT_NO_URL_CAST_FROM_STRING QT_USE_QSTRINGBUILDER)
endfunction()

# Markdown to blocks (md4c), code highlighting. No UI.
add_library(canalis_markdown STATIC
    src/markdown/MarkdownParser.h
    src/markdown/MarkdownParser.cpp
    src/markdown/CodeHighlighter.h
    src/markdown/CodeHighlighter.cpp
    src/markdown/MarkdownBlockModel.h
    src/markdown/MarkdownBlockModel.cpp
)
target_include_directories(canalis_markdown PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(canalis_markdown PUBLIC Qt6::Core PRIVATE md4c::md4c)
if(KF6SyntaxHighlighting_FOUND)
    target_link_libraries(canalis_markdown PRIVATE KF6::SyntaxHighlighting)
    target_compile_definitions(canalis_markdown PRIVATE CANALIS_HAVE_KSYNTAX)
    message(STATUS "Canalis: code highlighting with KSyntaxHighlighting ${KF6SyntaxHighlighting_VERSION}")
else()
    message(STATUS "Canalis: KSyntaxHighlighting not used; code blocks are plain")
endif()
canalis_warnings(canalis_markdown)

# Core + backends: no UI.
add_library(canalis_core STATIC
    src/core/AgentEvent.h
    src/core/AgentEvent.cpp
    src/core/IAgentBackend.h
    src/core/LineDiff.h
    src/core/LineDiff.cpp
    src/core/ToolPresentation.h
    src/core/ToolPresentation.cpp
    src/core/PermissionBroker.h
    src/core/PermissionBroker.cpp
    src/core/MessageModel.h
    src/core/MessageModel.cpp
    src/core/ChatSession.h
    src/core/ChatSession.cpp
    src/backends/claudecode/CliVersion.h
    src/backends/claudecode/CliVersion.cpp
    src/backends/claudecode/StreamJsonParser.h
    src/backends/claudecode/StreamJsonParser.cpp
    src/backends/claudecode/ClaudeCodeBackend.h
    src/backends/claudecode/ClaudeCodeBackend.cpp
    src/backends/fake/FakeBackend.h
    src/backends/fake/FakeBackend.cpp
)
target_include_directories(canalis_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(canalis_core PUBLIC Qt6::Core canalis_markdown)
canalis_warnings(canalis_core)

# Milestone 1 console spike.
qt_add_executable(canalis-spike src/apps/spike/main.cpp)
set_target_properties(canalis-spike PROPERTIES MACOSX_BUNDLE OFF WIN32_EXECUTABLE OFF)
target_link_libraries(canalis-spike PRIVATE canalis_core)
canalis_warnings(canalis-spike)

# QML UI (module "Canalis") as a static library, so tests can load the real QML.
qt_add_library(canalis_ui STATIC
    src/ui/AppUtil.h
    src/ui/AppUtil.cpp
)
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
qt_add_qml_module(canalis_ui
    URI Canalis
    VERSION 1.0
    OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/qml/Canalis
    QML_FILES
        qml/Main.qml
        qml/Theme.qml
        qml/ChatView.qml
        qml/MessageRow.qml
        qml/MarkdownBlock.qml
        qml/CodeBlock.qml
        qml/FlatButton.qml
        qml/Composer.qml
        qml/ToolCard.qml
        qml/DiffView.qml
        qml/OutputView.qml
        qml/ModeSelector.qml
)
target_include_directories(canalis_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src
                                      PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/ui) # for the generated type registration
target_link_libraries(canalis_ui PUBLIC canalis_core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2)
canalis_warnings(canalis_ui)

# The desktop app.
option(CANALIS_DEV_FIXTURES "Let --fake find fixtures by name in tests/fixtures (dev builds)" ON)
qt_add_executable(canalis src/apps/canalis/main.cpp)
set_target_properties(canalis PROPERTIES MACOSX_BUNDLE OFF WIN32_EXECUTABLE OFF)
target_link_libraries(canalis PRIVATE canalis_ui canalis_uiplugin)
target_compile_definitions(canalis PRIVATE CANALIS_VERSION="${PROJECT_VERSION}")
if(CANALIS_DEV_FIXTURES)
    target_compile_definitions(canalis PRIVATE CANALIS_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
endif()
canalis_warnings(canalis)

enable_testing()
add_subdirectory(tests)
