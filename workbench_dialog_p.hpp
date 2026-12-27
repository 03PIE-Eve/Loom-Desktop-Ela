/** @file workbench_dialog_p.hpp
 * @brief 工作台对话框共用窗口材质、焦点指示和输入操作区。
 */
#pragma once
#include <ElaDialog.h>
#include <QPointer>

class ElaWindow;
class QLabel;
class QPushButton;
namespace plugin_runtime::ui::detail {
/** @brief 共享工作台背景，审阅窗口可自行管理确认与取消。 */
class WorkbenchDialog : public ElaDialog {
public:
    /** @brief 只关联实际拥有本对话框的桌面窗口。 */
    explicit WorkbenchDialog(QWidget* parent);

protected:
    /** @brief 先画 Ela 材质，再叠加工作台壁纸。 */
    void paintEvent(QPaintEvent* event) override;
    /** @brief 壁纸可见性改变时同步刷新。 */
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QPointer<ElaWindow> owner_;
};

/** @brief 创建由调用方配置的工作台工具窗口。 */
ElaDialog* createWorkbenchDialog(QWidget* parent);

/** @brief 按正文换行计算高度。首次展示时居中，后续状态变化保持当前屏幕和位置。 */
void fitWorkbenchDialog(ElaDialog& dialog, int preferredWidth);

/** @brief 在父窗口所在屏幕内布置单项输入，校验和模态生命周期由调用方控制。 */
void prepareWorkbenchInput(ElaDialog& dialog, QLabel* caption, QWidget* field,
                           QPushButton* confirm, QPushButton* cancel, int preferredWidth);
}
