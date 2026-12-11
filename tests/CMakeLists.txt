qt_add_executable(test_parser test_parser.cpp)
set_target_properties(test_parser PROPERTIES MACOSX_BUNDLE OFF WIN32_EXECUTABLE OFF)
target_link_libraries(test_parser PRIVATE canalis_core Qt6::Test)
target_compile_definitions(test_parser PRIVATE
    CANALIS_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
    CANALIS_REPLAY_CLI="${CMAKE_CURRENT_SOURCE_DIR}/replay_cli.sh")
canalis_warnings(test_parser)
add_test(NAME test_parser COMMAND test_parser)

# Markdown blocks, highlighting, block model.
qt_add_executable(test_markdown test_markdown.cpp)
set_target_properties(test_markdown PROPERTIES MACOSX_BUNDLE OFF WIN32_EXECUTABLE OFF)
target_link_libraries(test_markdown PRIVATE canalis_core Qt6::Test)
target_compile_definitions(test_markdown PRIVATE CANALIS_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
canalis_warnings(test_markdown)
add_test(NAME test_markdown COMMAND test_markdown)

# ChatSession + MessageModel over FakeBackend.
qt_add_executable(test_chat test_chat.cpp)
set_target_properties(test_chat PROPERTIES MACOSX_BUNDLE OFF WIN32_EXECUTABLE OFF)
target_link_libraries(test_chat PRIVATE canalis_core Qt6::Test)
target_compile_definitions(test_chat PRIVATE CANALIS_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
canalis_warnings(test_chat)
add_test(NAME test_chat COMMAND test_chat)

# Tool cards: line diff, tool presentation, the model's tool rows.
qt_add_executable(test_tools test_tools.cpp)
set_target_properties(test_tools PROPERTIES MACOSX_BUNDLE OFF WIN32_EXECUTABLE OFF)
target_link_libraries(test_tools PRIVATE canalis_core Qt6::Test)
canalis_warnings(test_tools)
add_test(NAME test_tools COMMAND test_tools)

# Milestone 4: transcripts, history index, session manager (pool, resume, fork).
qt_add_executable(test_history test_history.cpp)
set_target_properties(test_history PROPERTIES MACOSX_BUNDLE OFF WIN32_EXECUTABLE OFF)
target_link_libraries(test_history PRIVATE canalis_core Qt6::Test)
target_compile_definitions(test_history PRIVATE
    CANALIS_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
    CANALIS_TEST_TMP="${CMAKE_BINARY_DIR}/test-tmp")
canalis_warnings(test_history)
add_test(NAME test_history COMMAND test_history)

# Milestone 5: attachments, lore names, models and effort, past chats with attachments.
qt_add_executable(test_polish test_polish.cpp)
set_target_properties(test_polish PROPERTIES MACOSX_BUNDLE OFF WIN32_EXECUTABLE OFF)
target_link_libraries(test_polish PRIVATE canalis_core Qt6::Test)
target_compile_definitions(test_polish PRIVATE
    CANALIS_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
    CANALIS_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    CANALIS_TEST_TMP="${CMAKE_BINARY_DIR}/test-tmp")
canalis_warnings(test_polish)
add_test(NAME test_polish COMMAND test_polish)

# Milestone 5: desktop notifications (with a recording notifier, nothing shown).
qt_add_executable(test_desktop test_desktop.cpp)
set_target_properties(test_desktop PROPERTIES MACOSX_BUNDLE OFF WIN32_EXECUTABLE OFF)
target_link_libraries(test_desktop PRIVATE canalis_platform Qt6::Test)
target_compile_definitions(test_desktop PRIVATE
    CANALIS_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
    CANALIS_TEST_TMP="${CMAKE_BINARY_DIR}/test-tmp")
canalis_warnings(test_desktop)
add_test(NAME test_desktop COMMAND test_desktop)

# The real QML, driven with key and mouse events, offscreen.
qt_add_executable(test_ui test_ui.cpp)
set_target_properties(test_ui PROPERTIES MACOSX_BUNDLE OFF WIN32_EXECUTABLE OFF)
target_link_libraries(test_ui PRIVATE canalis_ui canalis_uiplugin Qt6::Test)
target_compile_definitions(test_ui PRIVATE CANALIS_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
                                           CANALIS_TEST_TMP="${CMAKE_BINARY_DIR}/test-tmp")
canalis_warnings(test_ui)
add_test(NAME test_ui COMMAND test_ui)

# The real app, offscreen: replay fixtures, fail on any QML warning, save screenshots.
# History comes from the fixture transcripts, the cache goes under build/: never the user's own.
set(_canalis_offscreen "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_FORCE_STDERR_LOGGING=1")
set(_canalis_history --history-root ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/history
                     --data-dir ${CMAKE_BINARY_DIR}/test-tmp/smoke-data)
add_test(NAME app_smoke_turns
         COMMAND canalis --fake b_read,f_markdown --fake-delay 2 --theme light --size 1000x1100 --smoke ${_canalis_history}
                 --prompt "Read notes.txt" --prompt "Markdown sample"
                 --screenshot ${CMAKE_BINARY_DIR}/smoke_turns.png)
add_test(NAME app_smoke_permission
         COMMAND canalis --fake c_write_allow --fake-delay 2 --theme dark --size 900x700 --smoke ${_canalis_history}
                 --prompt "Write out.txt" --screenshot-at 2500
                 --screenshot ${CMAKE_BINARY_DIR}/smoke_permission.png)
# Milestone 3: every card type, permissions answered by the app itself.
add_test(NAME app_smoke_tools
         COMMAND canalis --fake g_bash,g_edit,h_agent,i_deny_reason,j_plan --fake-delay 2 --theme dark --size 1000x1600
                 --smoke ${_canalis_history} --auto-permission allow
                 --prompt "Run ls and touch" --prompt "Edit the poem" --prompt "Count with a subagent"
                 --prompt "Delete out.txt" --prompt "Plan a change"
                 --screenshot ${CMAKE_BINARY_DIR}/smoke_tools.png)
# Milestone 4: open a past conversation (with a subagent) from history, then continue it.
add_test(NAME app_smoke_history
         COMMAND canalis --fake a_text --fake-delay 2 --theme light --size 1200x900 --smoke ${_canalis_history}
                 --open c0d7ba94-c29a-426a-a0fb-91046606f388 --prompt "And now?"
                 --screenshot ${CMAKE_BINARY_DIR}/smoke_history.png)
# Milestone 5: a picture, a PDF and a text file sent with a message (lore model name in the header).
set(_canalis_attach ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/attach)
add_test(NAME app_smoke_attach
         COMMAND canalis --fake a_text --fake-delay 2 --theme dark --size 1100x800 --smoke ${_canalis_history}
                 --attach ${_canalis_attach}/signal.png --attach ${_canalis_attach}/signal.pdf
                 --attach ${_canalis_attach}/notes.md --prompt "What is in these files?"
                 --screenshot ${CMAKE_BINARY_DIR}/smoke_attach.png)
set_tests_properties(test_ui test_desktop test_polish app_smoke_attach app_smoke_turns app_smoke_permission app_smoke_tools app_smoke_history PROPERTIES ENVIRONMENT "${_canalis_offscreen}" TIMEOUT 90)
