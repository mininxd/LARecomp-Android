#pragma once

#include <memory>

namespace rex::ui {
class ImGuiDialog;
class ImGuiDrawer;
}  // namespace rex::ui

namespace mcla {

std::unique_ptr<rex::ui::ImGuiDialog> CreateFpsOverlayDialog(rex::ui::ImGuiDrawer* drawer);

}  // namespace mcla
