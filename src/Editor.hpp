#ifndef MINIVIM_EDITOR_HPP
#define MINIVIM_EDITOR_HPP

#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "Buffer.hpp"
#include "Command.hpp"
#include "Motion.hpp"
#include "Renderer.hpp"
#include "Terminal.hpp"
#include "Types.hpp"
#include "Window.hpp"

namespace sjtu {

class Editor {
public:
    explicit Editor(const std::filesystem::path& path = {});

    void Run();
    bool IsRunning() const noexcept;

private:
    struct Register {
        enum class Kind {
            Empty,
            Text,
            Macro,
        };

        Kind kind_{Kind::Empty};
        bool linewise_{false};
        std::vector<std::string> lines_{};
        std::vector<KeyEvent> keys_{};
    };

    struct RepeatRecord {
        bool valid_{false};
        bool is_visual_{false};
        std::vector<KeyEvent> keys_{};
        size_t count_{1};
        bool has_count_{false};
        bool visual_line_{false};
        size_t visual_size_{0};
        char visual_op_{0};
        std::vector<KeyEvent> visual_insert_keys_{};
    };

    struct VisualInfo {
        bool valid_{false};
        bool linewise_{false};
        size_t size_{0};
    };

    struct LineSnapshot {
        bool valid_{false};
        size_t row_{0};
        std::string content_{};
        size_t column_{0};
    };

    struct EditRange {
        bool ok_{false};
        bool linewise_{false};
        Position start_{};
        Position end_{};
    };

    struct VisualSelection {
        bool linewise_{false};
        Position start_{};
        Position end_exclusive_{};
        size_t start_row_{0};
        size_t end_row_{0};
        size_t char_count_{0};
    };

    void RefreshScreen();
    void SyncCursorContext();
    void ProcessKey(KeyEvent key, bool capture_enabled = true);

    void HandleInsert(KeyEvent key);
    bool ApplyInsertKey(KeyEvent key, bool record_key, bool replaying);
    void LeaveInsert();
    void HandleCommandLine(KeyEvent key);
    void LeaveCommandLine();
    void ExecuteCommandLine();
    bool HandleWriteCommand(const std::string& argument);
    bool HandleEditCommand(const std::string& argument, bool force);
    void HandleSetCommand(const std::string& argument);
    void HandleSearch(KeyEvent key);
    void FinalizeSearch();
    void HandleVisual(KeyEvent key);

    void ExecuteCommand(const Command& command);
    void ExecuteMotionCommand(const Command& command);
    void ExecuteOperatorMotion(const Command& command);
    void ExecuteOperatorLine(const Command& command);
    void ExecuteOperatorSearch(const Command& command);
    void ExecuteOperatorRange(const Command& command, const EditRange& range);
    void ExecuteInsertCommand(const Command& command);
    void ExecuteDeleteChar(const Command& command);
    void ExecuteDeleteToEnd(const Command& command, bool change);
    void ExecuteReplace(const Command& command);
    void ExecuteToggleCase(const Command& command);
    void ExecuteJoin(const Command& command);
    void ExecutePut(const Command& command);
    void ExecuteRepeat(const Command& command);
    void ExecuteUndo(size_t count);
    void ExecuteRedo(size_t count);
    void ExecuteUndoLine();
    void ExecuteVisualToggle(const Command& command);
    void ExecuteVisualOperator(const Command& command);
    void ExecuteVisualTextObject(const Command& command);
    void ExecuteSearchStart(const Command& command);
    void ExecuteMarkSet(const Command& command);
    void ExecuteMacroRecord(const Command& command);
    void ExecuteMacroPlay(const Command& command);
    void ExecuteWindowScroll(const Command& command);

    MotionContext MakeMotionContext() const;
    EditRange BuildRangeFromOutcome(const MotionOutcome& outcome, Position cursor) const;
    EditRange BuildLineRange(size_t first_row, size_t last_row) const;
    EditRange BuildCurrentLineRange(size_t count) const;
    void ConvertDeleteRangeAutoLinewise(EditRange& range, bool inclusive_empty_end = false) const;
    void ApplyStandaloneMotion(const MotionOutcome& outcome, const MotionSpec& spec);
    void ApplyRangeDelete(const EditRange& range, Position restore, const Command& command,
                          const std::vector<KeyEvent>& repeat_keys, size_t repeat_count, bool repeat_has_count);
    void ApplyRangeChange(const EditRange& range, Position restore, const Command& command,
                          bool deletion_effective, bool visual_restore, bool visual_line,
                          size_t visual_size, char visual_op);
    void ApplyShift(const EditRange& range, bool right, const Command& command);

    void EnterInsert(Position position, bool allow_line_end, bool initial_effective, Position restore_position,
                     std::vector<KeyEvent> repeat_prefix, size_t repeat_count, bool repeat_has_count,
                     size_t replay_count, bool visual_flag, bool visual_line, size_t visual_size, char visual_op,
                     std::vector<std::string> original_lines);

    std::string ExtractText(Position start, Position end) const;
    std::vector<std::string> SplitTextLines(const std::string& text) const;
    void DeleteCharRange(Position start, Position end);
    void WriteRegister(int reg, bool linewise, const std::vector<std::string>& lines);
    void WriteTextRegister(int reg, bool linewise, const std::string& text);
    const Register* ReadRegister(int reg) const;
    bool RegisterHasContent(const Register& reg) const;
    std::string MacroRegisterText(const std::vector<KeyEvent>& keys) const;

    void CommitEdit(Position restore, TrailingStyle style = TrailingStyle::Normal);
    void FlushGroup();
    void UpdateLineSnapshot(size_t row, std::optional<size_t> column = std::nullopt);
    void UpdateLineSnapshotCustom(size_t row, const std::string& content, size_t column);
    void RecordMarksSnapshot();
    void RestoreMarksForCurrent();

    void AdjustMarksInsertLines(size_t at_row, size_t count);
    void AdjustMarksDeleteLines(size_t start_row, size_t count);
    void AdjustMarksSplit(size_t row, size_t column, size_t old_length);
    void AdjustMarksJoin(size_t row, size_t old_length);
    void AdjustMarksCharDeleteRange(Position start, Position end);
    void AdjustMarksInsertRowsAfter(size_t row, size_t extra_rows);

    void FeedKeysInternal(const std::vector<KeyEvent>& keys);
    void PlaybackKeys(const std::vector<KeyEvent>& keys, size_t repeat);
    void StopRecording();
    void ReplayVisualRepeat(const RepeatRecord& record);
    void UpdateRepeatNormal(const std::vector<KeyEvent>& keys, size_t count, bool has_count);
    void UpdateRepeatVisual(bool linewise, size_t size, char op, const std::vector<KeyEvent>& insert_keys);
    void UpdateLastVisual(bool linewise, size_t size);
    VisualSelection BuildVisualSelection(bool linewise, Position anchor, Position active) const;
    void ApplyVisualSelectionOperator(char op, bool linewise, Position anchor, Position active, int reg, bool replay);
    void SetupVisualFromCursor(bool linewise, size_t size);

    Buffer buffer_;
    Terminal terminal_;
    Window window_;
    Renderer renderer_;
    NormalModeParser normal_parser_;

    Mode mode_{Mode::Normal};
    std::string command_;
    std::string message_;
    bool running_{true};

    SearchState search_{};
    std::string search_input_{};
    char search_leader_{'/'};
    size_t search_count_{1};
    bool pending_search_operator_{false};
    Command pending_search_command_{};
    bool search_visual_{false};
    bool search_visual_line_{false};

    std::array<std::optional<Position>, 26> marks_{};
    std::map<size_t, std::array<std::optional<Position>, 26>> mark_snapshots_{};

    std::array<Register, 26> registers_{};
    Register unnamed_{};
    bool recording_{false};
    int recording_register_{-1};
    std::vector<KeyEvent> recording_keys_{};
    int last_macro_register_{-1};
    size_t replay_depth_{0};
    size_t macro_depth_{0};
    bool macro_playback_active_{false};
    bool group_active_{false};
    bool group_has_edit_{false};
    Position group_restore_{};
    TrailingStyle group_style_{TrailingStyle::Normal};

    RepeatRecord repeat_{};
    VisualInfo last_visual_{};
    Position visual_anchor_{};
    bool visual_line_object_active_{false};

    LineSnapshot line_snapshot_{};

    bool insert_effective_{false};
    std::vector<KeyEvent> insert_keys_{};
    std::vector<KeyEvent> insert_repeat_prefix_{};
    size_t insert_repeat_count_{1};
    bool insert_repeat_has_count_{false};
    size_t insert_replay_count_{1};
    Position insert_restore_position_{};
    bool insert_visual_{false};
    bool insert_visual_line_{false};
    size_t insert_visual_size_{0};
    char insert_visual_op_{0};
    std::vector<std::string> insert_original_lines_{};

    bool show_number_{false};
    bool show_relativenumber_{false};
};

}

#endif
