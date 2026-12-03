# Ela 工作台使用指南

本指南介绍 Ela 桌面的设置和操作。 [版本记录](../CHANGELOG.md)

## 用户设置

从 **File → Open User Settings (JSON)**、设置页或命令面板打开用户设置。Windows 工作台将它放在 `%LOCALAPPDATA%\PluginWorkbench-79f2e725\preferences\settings.json`。文件使用 UTF-8 JSON，可以只保留需要自定义的键。删除某个键会恢复该项默认值。界面和文件共用同一份设置，外部编辑保存后会重新读取。发现格式错误时，桌面保留当前设置和文件内容，待修复后再应用。

```json
{
  "workbench.theme": "dark",
  "workbench.windowMaterial": "acrylic",
  "workbench.navigationMode": "compact",
  "workbench.navigationWidth": 240,
  "notifications.doNotDisturb": false
}
```

| 设置 | 可选值 |
| --- | --- |
| `workbench.theme` | `light`、`dark` |
| `workbench.windowMaterial` | `normal`、`elaMica`、`mica`、`micaAlt`、`acrylic`、`dwmBlur` |
| `workbench.pageTransition` | `none`、`popup`、`scale`、`flip`、`slide`、`blur` |
| `workbench.navigationMode` | `compact`、`expanded` |
| `workbench.navigationWidth` | 180–360，单位为逻辑像素 |
| `workbench.panelHeight` | 120–480，单位为逻辑像素 |
| `workbench.showUserCard` | 布尔值 |
| `workbench.wallpaper` | 背景图的绝对路径。空字符串或省略该项表示透明图层 |
| `notifications.doNotDisturb` | 布尔值 |
| `output.source` | 输出面板所选来源的标识 |

工作区的插件实例、启用状态和业务配置由 `session.yaml` 管理。在窗口材质设置中点击 **Clear Background Image** 可以移除背景图。窗口继续使用当前选中的材质。

## GitHub 账号

通过工作台账号卡片，或设置中 **Accounts → Manage GitHub connection…** 打开账号对话框。选择 **Connect GitHub**，在浏览器的 GitHub 账号菜单里切换到想连接的账号，然后在 GitHub 设备授权页输入 工作台显示的代码。也可以在已登录目标账号的浏览器窗口中输入代码。返回工作台后核对用户名和 GitHub 头像，再确认连接。工作台随即使用该账号的 API 配额重新检查平台更新。次级限流仍遵守 GitHub 的等待时间。

选择 **Switch account** 可以重新授权并确认另一个 GitHub 账号。取消或授权失败时会继续使用原账号。断开连接会清除本机登录凭据并恢复匿名更新。GitHub 端的授权可在 GitHub 账号设置中撤销。该入口需要安装启用了 GitHub 设备授权的工作区扩展插件。 [工作区扩展授权配置](https://github.com/03PIE-Eve/Loom-Workspace-Extensions/blob/main/README.md#github-account-connection)

## 扩展管理

按 **Ctrl+Shift+X** 聚焦首页的插件搜索，输入名称、标识或发布者，再点击卡片打开独立的详情窗口。详情窗口按主窗口的大小居中打开，可以拖动调整尺寸。图标右侧是名称、发布者、摘要和管理按钮。详情标签会渲染包内的 `README.md`，右栏显示当前记录的版本、标识、来源和工作区状态。旧包没有 README 时会显示其简介。

扩展作者可以声明分类、主页、源代码仓库、问题反馈和许可证。详情右栏展示该扩展提供的资料，可点击网页链接在默认浏览器查看。点击已安装扩展的分类，会回到首页筛选同一分类的插件。清空搜索框可恢复全部卡片。安装信息中的包大小是原始 `.pluginpkg` 文件的大小，安装时间是本机选中该版本的时间。

「功能」可查看包声明的默认实例配置、桌面提供的接口，以及当前工作区中属于该业务插件的页面、窗口和命令。

### 安装扩展

1. 使用首页的安装按钮，或在「文件」菜单选择「从扩展安装包安装…」，打开本地 `.pluginpkg`。也可以通过「从 GitHub 安装扩展」选择 GitHub 发布附件。
2. 核对名称、发布者、版本、扩展类型和 SHA-256。原生扩展包内的 DLL 会在工作台进程运行，使用你信任的来源。
3. 选择「确认安装」。首次安装业务扩展会在当前工作区创建并启用一个实例。已有该扩展的工作区会沿用保存的实例和配置，包括手动停用的实例。

安装记录属于当前 Windows 用户。打开另一个工作区后，可点击首页已安装扩展的卡片，在详情窗口选择「启用」。需要多个实例时，使用「添加实例」指定实例名和配置。「查看日志」打开输出面板中的对应来源。 [日志归档和查询](https://github.com/03PIE-Eve/Loom-Runtime-Logs)

### 更新与更改日志

含 `CHANGELOG.md` 的包在详情窗口中提供「更改日志」。可以通过「更新」同时启动多个已安装插件的下载，校验后依次提交。需重启的更新可以一次重启后生效。版本生效后，插件图标右上角显示未读红点。打开有未读提醒的卡片会直接显示该版本的更改日志，查看后清除提醒；手动切换到当前版本的更改日志也会清除提醒。刷新和启动不会自动打开说明或清除未读状态，候选包预览及等待重启的版本也不会清除当前版本的提醒。

### 停用、重装和卸载

启用和停用作用于当前工作区。如果多个实例的状态不同，展开主按钮旁的箭头可以选择另一个可用动作。卸载按钮旁的下拉菜单可选「从文件安装其他版本或重装…」。齿轮菜单提供当前插件可用的管理操作。

| 操作 | 生效范围 |
| --- | --- |
| 停用 | 停止当前工作区中该扩展的实例。首页卡片可单独开关某个实例。 |
| 从文件安装其他版本或重装 | 选择同一模块的新包或保留的旧包。确认区同时列出本机版本和所选版本。如果其他窗口已经更换该版本，需重新预览。已加载的 DLL 在重启后切换。 |
| 卸载 | 从当前用户的扩展目录移除，当前工作区停止相应实例。其他工作区在下次启动时看到缺失引用。 |
| 恢复缺失扩展 | 在扩展详情选择安装同一模块的包，沿用原实例名称、配置和启用状态。 |

扩展安装、恢复和调试使用平台指南。 [扩展兼容性与恢复](https://github.com/03PIE-Eve/Loom/blob/main/docs/extensions.md) · [外部扩展开发](https://github.com/03PIE-Eve/Loom/blob/main/docs/sdk-consumer.md)

## 切换桌面

安装桌面类型的包后，点击首页的桌面卡片，或在「设置 → 桌面」的菜单中选择已安装的桌面。在详情中选择「设为下次启动的桌面」，再选择「重启工作台」。工作台先保存当前工作区并完成清理。卸载当前使用的第三方桌面前，先切换到 Ela 并重启。 [启动器安全桌面与恢复](https://github.com/03PIE-Eve/Loom/blob/main/docs/extensions.md#切换桌面)

## 语言扩展

在插件管理中选择 **Install Extension** 打开本地语言 `.pluginpkg`，核对包信息后确认安装。打开语言扩展的卡片或详情中的启用开关，重启工作台 后生效。关闭开关后重启即可恢复英文。卸载当前语言扩展也可恢复英文。缺少扩展、扩展无法读取或某条文案没有翻译时，使用内置英文。 [语言包格式与资源](https://github.com/03PIE-Eve/Loom/blob/main/docs/desktop-settings.md#语言扩展)

## 宿主品牌展示

宿主在创建桌面前提供产品显示名、系统窗口图标、团队署名和深浅底图。桌面读取 Qt 应用信息，对产品展示字符串做本地化，并沿用 Ela 主题事件切换应用内图标。更新入口同时承担焦点、红点和进度展示，缺少图像时使用通用更新图标。系统图标在切换主题时保持稳定。关于页的横标保留 2:1 比例。更新服务缺席时从 Qt 宿主读取产品版本；SDK 的版本由开发者接口独立维护。

宿主拥有品牌资源。本地展示配置在下次启动生效，桌面负责根据背景和主题选择显示图标。

关闭最后一个页面后，空白区沿用当前主题的横标，以低透明度居中绘制。空白区按图片固有比例缩放，图像随主题切换，工作区状态独立。
