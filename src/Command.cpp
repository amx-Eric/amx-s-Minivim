#include "Command.hpp"

namespace sjtu {

namespace {

bool IsPrintableChar(char value) {
    return value >= 0x20 && value < 0x7F;
}

bool IsAsciiLetter(char value) {
    return value >= 'a' && value <= 'z';
}

}

void NormalModeParser::SetVisual(bool visual) {
    visual_ = visual;
}

void NormalModeParser::ClearTransient() {
    state_ = State::Idle;
    count_ = 0;
    has_count_ = false;
    op_count_ = 0;
    has_op_count_ = false;
    reg_ = -1;
    pending_op_ = 0;
    textobj_modifier_ = 0;
    find_kind_ = 0;
    keys_.clear();
}

void NormalModeParser::Reset() {
    ClearTransient();
    visual_ = false;
}

bool NormalModeParser::IsIdle() const {
    return state_ == State::Idle;
}

void NormalModeParser::AddDigit(size_t& count, bool& has_count, int digit) {
    if (!has_count) {
        has_count = true;
        count = static_cast<size_t>(digit);
        return;
    }
    if (count > (COUNT_MAX - static_cast<size_t>(digit)) / 10) {
        count = COUNT_MAX;
    } else {
        count = count * 10 + static_cast<size_t>(digit);
    }
}

size_t NormalModeParser::TotalCount() const {
    size_t first = has_count_ ? count_ : 1;
    size_t second = has_op_count_ ? op_count_ : 1;
    if (second == 0) {
        return first;
    }
    if (first > COUNT_MAX / second) {
        return COUNT_MAX;
    }
    return first * second;
}

bool NormalModeParser::HasAnyCount() const {
    return has_count_ || has_op_count_;
}

Command NormalModeParser::Emit(Command command) {
    command.count_ = TotalCount();
    command.has_count_ = HasAnyCount();
    command.reg_ = reg_;
    command.keys_ = std::move(keys_);
    ClearTransient();
    return command;
}

Command NormalModeParser::Cancel() {
    ClearTransient();
    return Command{};
}

Operator NormalModeParser::OperatorFromChar(char value) {
    switch (value) {
    case 'd':
        return Operator::Delete;
    case 'c':
        return Operator::Change;
    case 'y':
        return Operator::Yank;
    case '>':
        return Operator::IndentRight;
    case '<':
        return Operator::IndentLeft;
    default:
        return Operator::Delete;
    }
}

bool NormalModeParser::MapMotionChar(char value, MotionSpec& spec) {
    spec = MotionSpec{};
    switch (value) {
    case 'h':
        spec.kind_ = MotionKind::Left;
        return true;
    case 'l':
        spec.kind_ = MotionKind::Right;
        return true;
    case 'j':
        spec.kind_ = MotionKind::Down;
        return true;
    case 'k':
        spec.kind_ = MotionKind::Up;
        return true;
    case '0':
        spec.kind_ = MotionKind::LineStart;
        return true;
    case '^':
        spec.kind_ = MotionKind::FirstNonBlank;
        return true;
    case '$':
        spec.kind_ = MotionKind::LineEnd;
        return true;
    case 'w':
        spec.kind_ = MotionKind::WordForward;
        return true;
    case 'e':
        spec.kind_ = MotionKind::WordEnd;
        return true;
    case 'b':
        spec.kind_ = MotionKind::WordBackward;
        return true;
    case 'W':
        spec.kind_ = MotionKind::WORDForward;
        return true;
    case 'E':
        spec.kind_ = MotionKind::WORDEnd;
        return true;
    case 'B':
        spec.kind_ = MotionKind::WORDBackward;
        return true;
    case 'G':
        spec.kind_ = MotionKind::GotoLineLast;
        return true;
    case '%':
        spec.kind_ = MotionKind::Percent;
        return true;
    case 'n':
        spec.kind_ = MotionKind::SearchNext;
        return true;
    case 'N':
        spec.kind_ = MotionKind::SearchPrev;
        return true;
    default:
        return false;
    }
}

bool NormalModeParser::MapTextObjectChar(char modifier, char value, MotionSpec& spec) {
    spec = MotionSpec{};
    spec.kind_ = MotionKind::TextObject;
    spec.around_ = (modifier == 'a');
    switch (value) {
    case 'w':
        spec.object_ = TextObjType::Word;
        return true;
    case 'W':
        spec.object_ = TextObjType::WORD;
        return true;
    case 's':
        spec.object_ = TextObjType::Sentence;
        return true;
    case 'p':
        spec.object_ = TextObjType::Paragraph;
        return true;
    case '(':
    case ')':
    case 'b':
        spec.object_ = TextObjType::Paren;
        return true;
    case '[':
    case ']':
        spec.object_ = TextObjType::Bracket;
        return true;
    case '{':
    case '}':
    case 'B':
        spec.object_ = TextObjType::Brace;
        return true;
    case '<':
    case '>':
        spec.object_ = TextObjType::Angle;
        return true;
    case '"':
        spec.object_ = TextObjType::DoubleQuote;
        return true;
    case '\'':
        spec.object_ = TextObjType::SingleQuote;
        return true;
    case '`':
        spec.object_ = TextObjType::Backtick;
        return true;
    default:
        return false;
    }
}

bool NormalModeParser::IsOperatorContext() const {
    return pending_op_ != 0;
}

Command NormalModeParser::Feed(KeyEvent key) {
    switch (state_) {
    case State::Idle:
        return HandleIdle(key, visual_);
    case State::PendingOperator:
        return HandlePendingOperator(key);
    case State::TextObjectModifier:
    case State::TextObjectChar:
        return HandleTextObjectChar(key);
    case State::WaitingG:
        return HandleWaitingG(key);
    case State::WaitingZ:
        return HandleWaitingZ(key);
    case State::WaitingReplace:
        return HandleWaitingReplace(key);
    case State::WaitingMarkSet:
        return HandleWaitingMarkSet(key);
    case State::WaitingMarkJump:
        return HandleWaitingMarkJump(key);
    case State::WaitingFind:
        return HandleWaitingFind(key);
    case State::WaitingReg:
        return HandleWaitingReg(key);
    case State::WaitingQReg:
        return HandleWaitingQReg(key);
    case State::WaitingAtReg:
        return HandleWaitingAtReg(key);
    }
    return Command{};
}

Command NormalModeParser::HandleIdle(KeyEvent key, bool visual) {
    if (key.code_ == KeyCode::Escape) {
        if (visual) {
            Command command;
            command.kind_ = CommandKind::Escape;
            return Emit(command);
        }
        ClearTransient();
        return Command{};
    }

    if (!visual) {
        if (key.IsControl('r')) {
            keys_.push_back(key);
            Command command;
            command.kind_ = CommandKind::Redo;
            return Emit(command);
        }
        if (key.IsControl('e')) {
            keys_.push_back(key);
            Command command;
            command.kind_ = CommandKind::WindowScroll;
            command.scroll_ = ScrollKind::CtrlE;
            return Emit(command);
        }
        if (key.IsControl('y')) {
            keys_.push_back(key);
            Command command;
            command.kind_ = CommandKind::WindowScroll;
            command.scroll_ = ScrollKind::CtrlY;
            return Emit(command);
        }
        if (key.IsControl('d')) {
            keys_.push_back(key);
            Command command;
            command.kind_ = CommandKind::WindowScroll;
            command.scroll_ = ScrollKind::CtrlD;
            return Emit(command);
        }
        if (key.IsControl('u')) {
            keys_.push_back(key);
            Command command;
            command.kind_ = CommandKind::WindowScroll;
            command.scroll_ = ScrollKind::CtrlU;
            return Emit(command);
        }
    }

    MotionSpec arrow_spec;
    bool has_arrow_motion = true;
    switch (key.code_) {
    case KeyCode::Backspace:
        arrow_spec.kind_ = MotionKind::Left;
        break;
    case KeyCode::ArrowLeft:
        arrow_spec.kind_ = MotionKind::Left;
        break;
    case KeyCode::ArrowRight:
        arrow_spec.kind_ = MotionKind::Right;
        break;
    case KeyCode::ArrowUp:
        arrow_spec.kind_ = MotionKind::Up;
        break;
    case KeyCode::ArrowDown:
        arrow_spec.kind_ = MotionKind::Down;
        break;
    default:
        has_arrow_motion = false;
        break;
    }
    if (has_arrow_motion) {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::Motion;
        command.motion_ = arrow_spec;
        return Emit(command);
    }

    if (key.code_ != KeyCode::Character) {
        return Cancel();
    }

    char value = key.value_;
    if (value >= '0' && value <= '9' && (value != '0' || has_count_)) {
        AddDigit(count_, has_count_, value - '0');
        return Command{};
    }

    if (visual) {
        switch (value) {
        case '"':
            keys_.push_back(key);
            state_ = State::WaitingReg;
            return Command{};
        case 'v':
        case 'V': {
            keys_.push_back(key);
            Command command;
            command.kind_ = CommandKind::VisualToggle;
            command.char_arg_ = value;
            return Emit(command);
        }
        case 'd':
        case 'c':
        case 'y':
        case '>':
        case '<':
        case '~': {
            keys_.push_back(key);
            Command command;
            command.kind_ = CommandKind::VisualOperator;
            command.char_arg_ = value;
            if (value == 'd') {
                command.op_ = Operator::Delete;
            } else if (value == 'c') {
                command.op_ = Operator::Change;
            } else if (value == 'y') {
                command.op_ = Operator::Yank;
            } else if (value == '>') {
                command.op_ = Operator::IndentRight;
            } else if (value == '<') {
                command.op_ = Operator::IndentLeft;
            } else {
                command.op_ = Operator::ToggleCase;
            }
            return Emit(command);
        }
        case 'i':
        case 'a':
            keys_.push_back(key);
            textobj_modifier_ = value;
            state_ = State::TextObjectChar;
            return Command{};
        case 'f':
        case 'F':
        case 't':
        case 'T':
            keys_.push_back(key);
            find_kind_ = value;
            state_ = State::WaitingFind;
            return Command{};
        case '/':
        case '?': {
            keys_.push_back(key);
            Command command;
            command.kind_ = CommandKind::SearchStart;
            command.char_arg_ = value;
            return Emit(command);
        }
        case '`':
            keys_.push_back(key);
            state_ = State::WaitingMarkJump;
            return Command{};
        case 'g':
            keys_.push_back(key);
            state_ = State::WaitingG;
            return Command{};
        case 'z':
            keys_.push_back(key);
            state_ = State::WaitingZ;
            return Command{};
        default:
            break;
        }
        MotionSpec spec;
        if (MapMotionChar(value, spec)) {
            keys_.push_back(key);
            Command command;
            command.kind_ = CommandKind::Motion;
            command.motion_ = spec;
            return Emit(command);
        }
        return Cancel();
    }

    switch (value) {
    case '"':
        keys_.push_back(key);
        state_ = State::WaitingReg;
        return Command{};
    case 'q':
        keys_.push_back(key);
        state_ = State::WaitingQReg;
        return Command{};
    case '@':
        keys_.push_back(key);
        state_ = State::WaitingAtReg;
        return Command{};
    case 'Q': {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::MacroPlay;
        command.char_arg_ = 'Q';
        return Emit(command);
    }
    case 'm':
        keys_.push_back(key);
        state_ = State::WaitingMarkSet;
        return Command{};
    case '`':
        keys_.push_back(key);
        state_ = State::WaitingMarkJump;
        return Command{};
    case 'r':
        keys_.push_back(key);
        state_ = State::WaitingReplace;
        return Command{};
    case 'f':
    case 'F':
    case 't':
    case 'T':
        keys_.push_back(key);
        find_kind_ = value;
        state_ = State::WaitingFind;
        return Command{};
    case 'g':
        keys_.push_back(key);
        state_ = State::WaitingG;
        return Command{};
    case 'z':
        keys_.push_back(key);
        state_ = State::WaitingZ;
        return Command{};
    case 'd':
    case 'c':
    case 'y':
    case '>':
    case '<':
        keys_.push_back(key);
        pending_op_ = value;
        op_count_ = 0;
        has_op_count_ = false;
        state_ = State::PendingOperator;
        return Command{};
    case 'Y': {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::OperatorLine;
        command.op_ = Operator::Yank;
        return Emit(command);
    }
    case 'i':
    case 'I':
    case 'a':
    case 'A':
    case 'o':
    case 'O': {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::Insert;
        command.char_arg_ = value;
        return Emit(command);
    }
    case 'x':
    case 'X': {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::DeleteChar;
        command.char_arg_ = value;
        return Emit(command);
    }
    case 'D': {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::DeleteToEnd;
        command.char_arg_ = value;
        return Emit(command);
    }
    case 'C': {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::ChangeToEnd;
        command.char_arg_ = value;
        return Emit(command);
    }
    case '~': {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::ToggleCase;
        return Emit(command);
    }
    case 'J': {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::JoinLines;
        return Emit(command);
    }
    case 'p':
    case 'P': {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::Put;
        command.char_arg_ = value;
        return Emit(command);
    }
    case '.': {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::Repeat;
        return Emit(command);
    }
    case 'u': {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::Undo;
        return Emit(command);
    }
    case 'U': {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::UndoLine;
        return Emit(command);
    }
    case 'v':
    case 'V': {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::VisualToggle;
        command.char_arg_ = value;
        return Emit(command);
    }
    case '/':
    case '?': {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::SearchStart;
        command.char_arg_ = value;
        return Emit(command);
    }
    case ':': {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::CommandLineEnter;
        return Emit(command);
    }
    default:
        break;
    }

    MotionSpec spec;
    if (MapMotionChar(value, spec)) {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::Motion;
        command.motion_ = spec;
        return Emit(command);
    }
    return Cancel();
}

Command NormalModeParser::HandlePendingOperator(KeyEvent key) {
    if (key.code_ == KeyCode::Escape) {
        return Cancel();
    }

    if (key.code_ == KeyCode::Backspace) {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::OperatorMotion;
        command.op_ = OperatorFromChar(pending_op_);
        command.motion_.kind_ = MotionKind::Left;
        return Emit(command);
    }

    MotionSpec arrow_spec;
    bool has_arrow_motion = true;
    switch (key.code_) {
    case KeyCode::ArrowLeft:
        arrow_spec.kind_ = MotionKind::Left;
        break;
    case KeyCode::ArrowRight:
        arrow_spec.kind_ = MotionKind::Right;
        break;
    case KeyCode::ArrowUp:
        arrow_spec.kind_ = MotionKind::Up;
        break;
    case KeyCode::ArrowDown:
        arrow_spec.kind_ = MotionKind::Down;
        break;
    default:
        has_arrow_motion = false;
        break;
    }
    if (has_arrow_motion) {
        keys_.push_back(key);
        Command command;
        command.kind_ = CommandKind::OperatorMotion;
        command.op_ = OperatorFromChar(pending_op_);
        command.motion_ = arrow_spec;
        return Emit(command);
    }

    if (key.code_ != KeyCode::Character) {
        return Cancel();
    }

    char value = key.value_;
    if (value >= '0' && value <= '9') {
        if (value == '0' && !has_op_count_) {
            keys_.push_back(key);
            Command command;
            command.kind_ = CommandKind::OperatorMotion;
            command.op_ = OperatorFromChar(pending_op_);
            command.motion_.kind_ = MotionKind::LineStart;
            return Emit(command);
        }
        AddDigit(op_count_, has_op_count_, value - '0');
        return Command{};
    }

    if (value == 'i' || value == 'a') {
        keys_.push_back(key);
        textobj_modifier_ = value;
        state_ = State::TextObjectChar;
        return Command{};
    }

    keys_.push_back(key);

    if (value == pending_op_) {
        Command command;
        command.kind_ = CommandKind::OperatorLine;
        command.op_ = OperatorFromChar(pending_op_);
        return Emit(command);
    }

    if (value == 'g') {
        state_ = State::WaitingG;
        return Command{};
    }
    if (value == '`') {
        state_ = State::WaitingMarkJump;
        return Command{};
    }
    if (value == 'f' || value == 'F' || value == 't' || value == 'T') {
        find_kind_ = value;
        state_ = State::WaitingFind;
        return Command{};
    }
    if (value == '/' || value == '?') {
        Command command;
        command.kind_ = CommandKind::OperatorSearch;
        command.op_ = OperatorFromChar(pending_op_);
        command.char_arg_ = value;
        return Emit(command);
    }

    MotionSpec spec;
    if (MapMotionChar(value, spec)) {
        Command command;
        command.kind_ = CommandKind::OperatorMotion;
        command.op_ = OperatorFromChar(pending_op_);
        command.motion_ = spec;
        return Emit(command);
    }
    return Cancel();
}

Command NormalModeParser::HandleTextObjectChar(KeyEvent key) {
    if (key.code_ != KeyCode::Character) {
        return Cancel();
    }
    MotionSpec spec;
    if (!MapTextObjectChar(textobj_modifier_, key.value_, spec)) {
        return Cancel();
    }
    keys_.push_back(key);
    Command command;
    if (visual_) {
        command.kind_ = CommandKind::VisualTextObject;
        command.motion_ = spec;
        return Emit(command);
    }
    if (!IsOperatorContext()) {
        return Cancel();
    }
    command.kind_ = CommandKind::OperatorMotion;
    command.op_ = OperatorFromChar(pending_op_);
    command.motion_ = spec;
    return Emit(command);
}

Command NormalModeParser::HandleWaitingG(KeyEvent key) {
    if (key.code_ != KeyCode::Character) {
        return Cancel();
    }
    char value = key.value_;
    MotionSpec spec;
    if (value == 'g') {
        spec.kind_ = MotionKind::GotoLineFirst;
    } else if (value == 'e') {
        spec.kind_ = MotionKind::WordEndBackward;
    } else if (value == 'E') {
        spec.kind_ = MotionKind::WORDEndBackward;
    } else {
        return Cancel();
    }
    keys_.push_back(key);
    Command command;
    command.motion_ = spec;
    if (!visual_ && IsOperatorContext()) {
        command.kind_ = CommandKind::OperatorMotion;
        command.op_ = OperatorFromChar(pending_op_);
    } else {
        command.kind_ = CommandKind::Motion;
    }
    return Emit(command);
}

Command NormalModeParser::HandleWaitingZ(KeyEvent key) {
    if (key.code_ != KeyCode::Character) {
        return Cancel();
    }
    char value = key.value_;
    Command command;
    command.kind_ = CommandKind::WindowScroll;
    if (value == 't') {
        command.scroll_ = ScrollKind::ZTop;
    } else if (value == 'z') {
        command.scroll_ = ScrollKind::ZCenter;
    } else if (value == 'b') {
        command.scroll_ = ScrollKind::ZBottom;
    } else {
        return Cancel();
    }
    keys_.push_back(key);
    return Emit(command);
}

Command NormalModeParser::HandleWaitingReplace(KeyEvent key) {
    if (key.code_ != KeyCode::Character) {
        return Cancel();
    }
    char value = key.value_;
    if (!IsPrintableChar(value) && value != '\t') {
        return Cancel();
    }
    keys_.push_back(key);
    Command command;
    command.kind_ = CommandKind::ReplaceChar;
    command.char_arg_ = value;
    return Emit(command);
}

Command NormalModeParser::HandleWaitingMarkSet(KeyEvent key) {
    if (key.code_ != KeyCode::Character || !IsAsciiLetter(key.value_)) {
        return Cancel();
    }
    keys_.push_back(key);
    Command command;
    command.kind_ = CommandKind::MarkSet;
    command.mark_ = key.value_;
    return Emit(command);
}

Command NormalModeParser::HandleWaitingMarkJump(KeyEvent key) {
    if (key.code_ != KeyCode::Character || !IsAsciiLetter(key.value_)) {
        return Cancel();
    }
    keys_.push_back(key);
    MotionSpec spec;
    spec.kind_ = MotionKind::MarkJump;
    spec.mark_ = key.value_;
    Command command;
    command.motion_ = spec;
    if (!visual_ && IsOperatorContext()) {
        command.kind_ = CommandKind::OperatorMotion;
        command.op_ = OperatorFromChar(pending_op_);
    } else {
        command.kind_ = CommandKind::Motion;
    }
    return Emit(command);
}

Command NormalModeParser::HandleWaitingFind(KeyEvent key) {
    if (key.code_ != KeyCode::Character) {
        return Cancel();
    }
    char value = key.value_;
    if (!IsPrintableChar(value) && value != '\t') {
        return Cancel();
    }
    MotionSpec spec;
    switch (find_kind_) {
    case 'f':
        spec.kind_ = MotionKind::FindChar;
        break;
    case 'F':
        spec.kind_ = MotionKind::FindCharBackward;
        break;
    case 't':
        spec.kind_ = MotionKind::TillChar;
        break;
    case 'T':
        spec.kind_ = MotionKind::TillCharBackward;
        break;
    default:
        return Cancel();
    }
    spec.char_arg_ = value;
    keys_.push_back(key);
    Command command;
    command.motion_ = spec;
    if (!visual_ && IsOperatorContext()) {
        command.kind_ = CommandKind::OperatorMotion;
        command.op_ = OperatorFromChar(pending_op_);
    } else {
        command.kind_ = CommandKind::Motion;
    }
    return Emit(command);
}

Command NormalModeParser::HandleWaitingReg(KeyEvent key) {
    if (key.code_ != KeyCode::Character || !IsAsciiLetter(key.value_)) {
        return Cancel();
    }
    keys_.push_back(key);
    reg_ = key.value_ - 'a';
    state_ = State::Idle;
    return Command{};
}

Command NormalModeParser::HandleWaitingQReg(KeyEvent key) {
    if (key.code_ != KeyCode::Character || !IsAsciiLetter(key.value_)) {
        return Cancel();
    }
    keys_.push_back(key);
    Command command;
    command.kind_ = CommandKind::MacroRecord;
    command.mark_ = key.value_;
    command.mark_reg_ = key.value_ - 'a';
    return Emit(command);
}

Command NormalModeParser::HandleWaitingAtReg(KeyEvent key) {
    if (key.code_ != KeyCode::Character || !IsAsciiLetter(key.value_)) {
        return Cancel();
    }
    keys_.push_back(key);
    Command command;
    command.kind_ = CommandKind::MacroPlay;
    command.mark_ = key.value_;
    command.mark_reg_ = key.value_ - 'a';
    return Emit(command);
}

}
