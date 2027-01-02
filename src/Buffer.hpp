#ifndef MINIVIM_BUFFER_HPP
#define MINIVIM_BUFFER_HPP

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "Types.hpp"

namespace sjtu {

enum class TrailingStyle {
    Normal,
    NoFinalNewline,
    EmptyZero,
};

struct BufferState {
    std::vector<std::string> lines{};
    Position restore{};
    TrailingStyle style{TrailingStyle::Normal};
    size_t id{0};
};

class Buffer {
public:
    explicit Buffer(const std::filesystem::path& path = {});

    size_t GetLineCount() const;
    const std::string& GetLineAt(size_t row) const;
    std::vector<std::string>& Lines();
    const std::vector<std::string>& Lines() const;

    const std::filesystem::path& GetPath() const;
    bool HasPath() const;
    std::string GetDisplayName() const;
    bool IsModified() const;

    void InsertCharacter(size_t row, size_t column, char value);
    void EraseCharacter(size_t row, size_t column);
    void SplitLine(size_t row, size_t column);
    void JoinLine(size_t row);

    void Save();
    void SaveAs(const std::filesystem::path& path);
    void WriteToPath(const std::filesystem::path& path) const;
    void LoadFile(const std::filesystem::path& path);
    void SetPath(const std::filesystem::path& path);
    void MarkSavedCurrent();

    size_t GetCurrentId() const;
    bool PushEdit(Position restore, TrailingStyle style);
    void MarkDirty();
    std::optional<Position> Undo(size_t count);
    std::optional<Position> Redo(size_t count);
    TrailingStyle GetStyle() const;
    size_t GetVersion() const;
    void TouchVersion();

private:
    void ResetHistory();

    std::vector<std::string> lines_{std::string()};
    std::filesystem::path path_{};
    std::vector<BufferState> history_{};
    size_t index_{0};
    size_t saved_id_{0};
    size_t next_id_{1};
    TrailingStyle style_{TrailingStyle::Normal};
    bool modified_{false};
    size_t version_{0};
};

}

#endif
