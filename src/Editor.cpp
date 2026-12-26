#include "Editor.hpp"

#include <algorithm>
#include <cctype>
#include <exception>

//以下提示均可用于Basic部分的实现,部分函数在Advanced部分中需要修改
//在该文件中,有些函数我们完整保留了正确的实现,有些函数去掉了一些,其余的完全需要你自己填写
namespace sjtu {

namespace {
//匿名namespace,提供了只给当前文件使用的辅助函数

std::string Trim(std::string value) {
    //去掉字符串两端的空白,保留中间的内容;全部是空白时返回空字符串
    //你可以分别从两端找到第一个非空白字符,注意反向迭代器转回正向迭代器时的边界
    auto start = value.begin();
    while (start != value.end() && (*start) == ' ') {
        ++start;
    }
    
    auto end = value.end();
    while (end != start && *(end - 1) == ' ') {
        --end;
    }
    
    return std::string(start, end);
}

//判断是否为ASCII可打印字符,Tab由插入模式另外处理
bool IsPrintable(char value) { return value >= 0x20U && value < 0x7FU; }

} // namespace

//用path初始化文件缓冲区,Terminal构造时会准备好终端输入环境
Editor::Editor(const std::filesystem::path& path) : buffer_(path), terminal_() {}

void Editor::Run() {
    //每轮先刷新画面,再读取并处理一个按键;退出循环后清屏
    while (running_) {
        RefreshScreen();
        ProcessKey(terminal_.ReadKey());
    }
    terminal_.ClearScreen();
}

//返回编辑器是否还需要继续运行
bool Editor::IsRunning() const noexcept { return running_; }

void Editor::RefreshScreen() {
    //1. 获取终端大小(GetScreenSize),更新窗口可显示的范围,并让光标落在可见区域内
    auto screen_size = terminal_.GetScreenSize();
    window_.Resize(screen_size);
    window_.EnsureCursorVisible(buffer_);
    //2. 把当前模式、命令和提示打包成RenderState
    RenderState state;
    state.mode_ = mode_;
    state.command_ = command_;
    state.message_ = message_;
    //3. 让Renderer生成一帧字符串,再交给Terminal输出
    std::string output = renderer_.Render(buffer_, window_, state);
    terminal_.WriteOutput(output);
    //这里是你唯一需要调用Terminal中的接口的地方,请调用WriteOutput
}

void Editor::ProcessKey(KeyEvent key) {
    //1. (可选)先处理所有模式都能使用的Ctrl-Q,用于紧急退出
    if (key.IsControl('q')) {
        running_ = false;
        return;
    }
    //2. 按当前模式分发给命令行或插入模式的处理函数
    switch (mode_) {
    case Mode::Insert:
        HandleInsert(key);
        return;
    case Mode::CommandLine:
        HandleCommandLine(key);
        return;
    case Mode::Normal:
        break;
    }
    //3. Normal模式下清除旧提示,将按键交给parser,再执行生成的Action
    message_.clear();
    EditorAction action = normal_parser_.Feed(key);
    Execute(action);
}

void Editor::Execute(const EditorAction& action) {
    //根据Action的种类调用对应模块
    switch (action.kind_) {
    case ActionKind::None:
        return;
    case ActionKind::Move:
        window_.ApplyMotion(buffer_, action.motion_.value());
        return;
    case ActionKind::InsertBefore:{
        Position pos = window_.GetCursor();
        EnterInsert(pos);
        return;
    }
    case ActionKind::InsertAfter: {
        Position pos = window_.GetCursor();
        const auto& line = buffer_.GetLineAt(pos.row_);
        if (!line.empty()) {
            pos.column_++;
        }
        EnterInsert(pos);
        return;
    }
    case ActionKind::EnterCommandLine:
        mode_ = Mode::CommandLine;
        command_.clear();
        message_.clear();
        return;
    }
}

//Insert模式下Editor对于KeyEvent的处理.
void Editor::HandleInsert(KeyEvent key) {
    //在该函数中你需要同时照顾Buffer和Window的状态
    //1. 若是Escape退出插入模式
    if (key.code_ == KeyCode::Escape) {
        LeaveInsert();
        return;
    }

    //2. Enter在光标处分行,光标移动到新行开头
    auto cursor_ = window_.GetCursor();
    if (key.code_ == KeyCode::Enter) {
        buffer_.SplitLine(cursor_.row_, cursor_.column_);
        cursor_.row_++;
        cursor_.column_ = 0;
        window_.SetCursor(buffer_, cursor_, true);
        return;
    }

    //3. Backspace删除前一个字符;若在行首且不是第一行,则与上一行合并
    if (key.code_ == KeyCode::Backspace) {
        if (cursor_.column_ > 0) {
            // 不在行首，删除前一个字符
            buffer_.EraseCharacter(cursor_.row_, cursor_.column_ - 1);
            cursor_.column_--;
        } else if (cursor_.row_ > 0) {
            // 在行首且不是第一行，合并上一行
            cursor_.row_--;
            cursor_.column_ = buffer_.GetLineAt(cursor_.row_).size();
            buffer_.JoinLine(cursor_.row_);
        }
        window_.SetCursor(buffer_, cursor_, true);
        return;
    }

    //4. 可打印字符和Tab插入当前位置,光标向后移动一列
    //修改内容后记得同步Window中的光标,插入模式允许光标位于line.size()
     if (key.code_ == KeyCode::Character) {
        char value = key.value_;
        if (value == '\t' || IsPrintable(value)) {
            buffer_.InsertCharacter(cursor_.row_, cursor_.column_, value);
            cursor_.column_++;
            window_.SetCursor(buffer_, cursor_, true);
        }
        return;
    }    
}
void Editor::EnterInsert(Position position) {
    //切换到Insert模式,设置插入位置并清除旧提示;允许光标停在行尾字符之后
    mode_ = Mode::Insert;
    message_.clear();
    window_.SetCursor(buffer_, position, true);
}

void Editor::LeaveInsert() {
    //从插入位置回到Normal模式的字符位置:不在行首时先左移一列,再限制光标范围
    mode_ = Mode::Normal;
    auto cursor = window_.GetCursor();
    if (cursor.column_ > 0) {
        cursor.column_--;
    }
    window_.SetCursor(buffer_, cursor, false);
}



void Editor::HandleCommandLine(KeyEvent key) {
    //命令内容保存在command_中,不修改Buffer
    //Escape取消命令,Enter执行命令,Backspace/Delete删除末尾字符,可打印字符追加到末尾
    //注意空命令不能再删除字符
    if (key.code_ == KeyCode::Escape) {
        LeaveCommandLine();
        return;
    }
    
    if (key.code_ == KeyCode::Enter) {
        ExecuteCommandLine();
        return;
    }
    
    if (key.code_ == KeyCode::Backspace) {
        if (!command_.empty()) {
            command_.pop_back();
        }
        return;
    }
    
    if (key.code_ == KeyCode::Character) {
        char value = key.value_;
        if (IsPrintable(value)) {
            command_.push_back(value);
        }
        return;
    }
}

void Editor::ExecuteCommandLine() {
    //1. 保存去掉首尾空白后的命令(用trim),再退出命令行模式,因为退出会清空command_
    //2. 空命令直接返回,否则按第一个空格或Tab拆成命令名和参数
    //3. 在Basic部分中你会发现最后命令就一个命令名,直接根据要求的命令名执行
    //4. 无法识别的命令写入message_,供下一次刷新显示
    std::string cmd = Trim(command_);
    LeaveCommandLine();  // 先退出，因为会清空 command_
    
    if (cmd.empty()) {
        return;
    }
    
    // 拆分命令名和参数
    std::string name;
    std::string arg;
    auto pos = cmd.find_first_of(" \t");
    if (pos == std::string::npos) {
        name = cmd;
    } else {
        name = cmd.substr(0, pos);
        arg = Trim(cmd.substr(pos + 1));
    }
    
    // 执行命令
    if (name == "wq" || name == "wq!") {
        if (SaveBuffer(arg.empty() ? std::filesystem::path{} : std::filesystem::path(arg))) {
            running_ = false;
        }
    } else if (name == "q!" || name == "quit!") {
        running_ = false;
    } else {
        message_ = "E492: Not an editor command: " + cmd;
    }
}

void Editor::LeaveCommandLine() {
    //恢复Normal模式并清空正在输入的命令
    mode_ = Mode::Normal;
    command_.clear();
}


bool Editor::SaveBuffer(const std::filesystem::path& path) {
    //1. path为空时调用Save,否则调用SaveAs
    //2. 捕获保存时的异常,把错误写入message_并返回false
    //3. 成功后生成包含文件名和行数的提示,返回true,供wq判断是否可以退出
    try {
        if (path.empty()) {
            buffer_.Save();
        } else {
            buffer_.SaveAs(path);
        }
        
        // 生成提示信息
        std::string filename = buffer_.GetDisplayName();
        size_t lines = buffer_.GetLineCount();
        message_ = "\"" + filename + "\" " + std::to_string(lines) + "L";
        
        return true;
    } catch (const std::exception& e) {
        message_ = e.what();
        return false;
    }
}

} // namespace sjtu
