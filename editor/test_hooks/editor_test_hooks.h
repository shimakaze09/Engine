// Makes the editor's start fail where no headless run can make it fail for
// real.

#pragma once

namespace engine::editor {

/// While set, initialize_editor fails at the ImGui backend step, after the
/// console capture and every other early resource is acquired: the failure
/// a windowed run reaches when a backend refuses.
void inject_editor_initialize_failure(bool fail) noexcept;

} // namespace engine::editor
