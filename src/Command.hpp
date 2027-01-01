#ifndef MINIVIM_COMMAND_HPP
#define MINIVIM_COMMAND_HPP

#include <cstddef>
#include <vector>

#include "Key.hpp"
#include "Types.hpp"

namespace sjtu {

enum class Operator {
    Delete,
    Change,
    Yank,
    IndentRight,
    IndentLeft,
    ToggleCase,
};

enum class TextObjType {
    Word,
    WORD,
    Sentence,
    Paragraph,
    Paren,
    Bracket,
    Brace,
    Angle,
    DoubleQuote,
    SingleQuote,
    Backtick,
};

enum class MotionKind {
    Left,
    Right,
    Down,
    Up,
    LineStart,
    FirstNonBlank,
    LineEnd,
    WordForward,
    WordEnd,
    WordBackward,
    WordEndBackward,
    WORDForward,
    WORDEnd,
    WORDBackward,
    WORDEndBackward,
    GotoLineFirst,
    GotoLineLast,
    Percent,
    SearchNext,
    SearchPrev,
    MarkJump,
    FindChar,
    TillChar,
    FindCharBackward,
    TillCharBackward,
    TextObject,
};

struct MotionSpec {
    MotionKind kind_{MotionKind::Left};
    char char_arg_{0};
    char mark_{0};
    bool around_{false};
    TextObjType object_{TextObjType::Word};
};

enum class ScrollKind {
    ZTop,
    ZCenter,
    ZBottom,
    CtrlE,
    CtrlY,
    CtrlD,
    CtrlU,
};

enum class CommandKind {
    None,
    Motion,
    OperatorMotion,
    OperatorLine,
    OperatorSearch,
    Insert,
    DeleteChar,
    DeleteToEnd,
    ChangeToEnd,
    ReplaceChar,
    ToggleCase,
    JoinLines,
    Put,
    Repeat,
    Undo,
    Redo,
    UndoLine,
    VisualToggle,
    VisualOperator,
    VisualTextObject,
    SearchStart,
    MarkSet,
    MacroRecord,
    MacroPlay,
    WindowScroll,
    CommandLineEnter,
    Escape,
};

struct Command {
    CommandKind kind_{CommandKind::None};
    size_t count_{1};
    bool has_count_{false};
    int reg_{-1};
    Operator op_{Operator::Delete};
    MotionSpec motion_{};
    char char_arg_{0};
    char mark_{0};
    int mark_reg_{-1};
    ScrollKind scroll_{ScrollKind::ZTop};
    std::vector<KeyEvent> keys_{};
};

class NormalModeParser {
public:
    Command Feed(KeyEvent key);
    void SetVisual(bool visual);
    void Reset();
    bool IsIdle() const;

private:
    enum class State {
        Idle,
        PendingOperator,
        TextObjectModifier,
        TextObjectChar,
        WaitingG,
        WaitingZ,
        WaitingReplace,
        WaitingMarkSet,
        WaitingMarkJump,
        WaitingFind,
        WaitingReg,
        WaitingQReg,
        WaitingAtReg,
    };

    static constexpr size_t COUNT_MAX = 1000000;

    Command FeedNormal(KeyEvent key);
    Command FeedVisual(KeyEvent key);
    Command HandleIdle(KeyEvent key, bool visual);
    Command HandlePendingOperator(KeyEvent key);
    Command HandleTextObjectChar(KeyEvent key);
    Command HandleWaitingG(KeyEvent key);
    Command HandleWaitingZ(KeyEvent key);
    Command HandleWaitingReplace(KeyEvent key);
    Command HandleWaitingMarkSet(KeyEvent key);
    Command HandleWaitingMarkJump(KeyEvent key);
    Command HandleWaitingFind(KeyEvent key);
    Command HandleWaitingReg(KeyEvent key);
    Command HandleWaitingQReg(KeyEvent key);
    Command HandleWaitingAtReg(KeyEvent key);

    static void AddDigit(size_t& count, bool& has_count, int digit);
    size_t TotalCount() const;
    bool HasAnyCount() const;
    Command Emit(Command command);
    Command Cancel();
    void ClearTransient();
    static Operator OperatorFromChar(char value);
    static bool MapMotionChar(char value, MotionSpec& spec);
    static bool MapTextObjectChar(char modifier, char value, MotionSpec& spec);
    bool IsOperatorContext() const;

    State state_{State::Idle};
    bool visual_{false};
    size_t count_{0};
    bool has_count_{false};
    size_t op_count_{0};
    bool has_op_count_{false};
    int reg_{-1};
    char pending_op_{0};
    char textobj_modifier_{0};
    char find_kind_{0};
    std::vector<KeyEvent> keys_{};
};

}

#endif
