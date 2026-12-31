# Klara v1.4.6

## 简体中文

**清澜 Klara v1.4.6 — 稳定性修复与体验打磨**

- **修复最小化闪退**：彻底修复点击窗口右上角「最小化 `—`」时在渲染帧中途释放界面上下文导致的崩溃，并增加全链路帧内重入保护与上下文空指针防护。
- **修复休眠/显卡重置后黑屏**：自动检测 DirectX 11 设备丢失或显卡驱动重置并在后台无感重建渲染环境，唤醒电脑更稳定。
- **优化重复启动主窗口唤起**：软件已隐藏至托盘时，再次双击桌面图标将平滑唤起主窗口，消除黑屏闪烁并自动同步音频状态。
- **完善 5 国语言更新说明解析**：软件内「检查更新」弹窗现可按当前界面语言精准展示对应语言的更新日志，并统一引导下载完整安装版或便携版。
- **清爽精简发版附件**：Release 仅提供安装版、便携版与校验文件，避免误下裸程序文件。

**下载与验证**
- **一键安装版（推荐）**：`Klara_v1.4.6_Setup.exe`（支持开始菜单与 Windows 设置一键无损卸载）
- **绿色便携版**：`Klara_v1.4.6_Win64.zip`（解压即用，内置 `Uninstall.exe` 无损卸载器）
- 两个版本均已内置开源 DeepFilterNet3 模型与 6 套官方实测预设，所有文件由 GitHub Actions 云端透明编译并附 `SHA256SUMS.txt`。

---

## 繁體中文

**清瀾 Klara v1.4.6 — 穩定性修復與體驗打磨**

- **修復最小化閃退**：徹底修復點擊視窗右上角「最小化 `—`」時在渲染中途釋放介面資源導致的崩潰，並加入完整幀內重入保護。
- **修復休眠／顯卡重設後黑屏**：自動偵測 DirectX 11 裝置遺失或驅動重設並無感重建畫面，喚醒電腦更穩定。
- **優化重複啟動喚醒體驗**：程式已收納至系統匣時，再次雙擊桌面捷徑將平滑喚出主視窗，消除短暫黑屏閃爍。
- **完善 5 國語言更新說明**：軟體內建更新視窗依目前介面語言精準顯示對應更新紀錄，並引導下載完整安裝版或可攜版。
- **精簡發版附件**：Release 僅提供安裝版、可攜版與雜湊校驗檔，避免誤載單一執行檔。

**下載與驗證**
- **一鍵安裝版（推薦）**：`Klara_v1.4.6_Setup.exe`（支援開始功能表與 Windows 設定一鍵無損移除）
- **綠色可攜版**：`Klara_v1.4.6_Win64.zip`（解壓即用，內建 `Uninstall.exe` 無損移除工具）
- 兩個版本皆內建開源 DeepFilterNet3 模型與 6 套官方實測預設，並附 `SHA256SUMS.txt` 供驗證。

---

## English

**Klara v1.4.6 — Stability Fixes & Polish**

- **Fixed Minimize Crash**: Resolved a crash triggered when clicking the top-right Minimize button while a UI frame was still rendering, backed by a full in-frame re-entrancy guard and context safety checks.
- **GPU Reset / Sleep Recovery**: Automatically detects DirectX 11 device-removed or driver-reset events and cleanly recovers the UI without black screens.
- **Flicker-Free Single-Instance Restore**: Re-launching Klara from Desktop or Start Menu while hidden in the tray now smoothly invokes `showFromTray()` with zero uninitialized frame flash.
- **5-Language In-App Release Notes**: The in-app Update modal now cleanly extracts the matching language section from 5-language release notes and directs cleanly to the full installer or portable package.
- **Cleaner Release Assets**: Releases now ship only the Windows Installer, Portable ZIP, and `SHA256SUMS.txt`.

**Download & Verification**
- **Windows Installer (Recommended)**: `Klara_v1.4.6_Setup.exe` (one-click setup with clean Windows Settings uninstall)
- **Portable ZIP**: `Klara_v1.4.6_Win64.zip` (extract and run, bundles lossless `Uninstall.exe`)
- Both packages include open-source DeepFilterNet3 and all 6 official presets, built transparently via GitHub Actions with `SHA256SUMS.txt`.

---

## 日本語

**Klara v1.4.6 — 安定性修正と改善**

- **最小化時のクラッシュを修正**：タイトルバー右上の最小化ボタン押下時に描画途中で UI コンテキストが破棄される不具合を根本修正し、再入防止ガードを追加しました。
- **スリープ復帰・GPU リセット耐性を強化**：DirectX 11 デバイスロストを自動検知して安全に再初期化し、黒画面を防ぎます。
- **二重起動時の復帰を滑らかに改善**：トレイ収納中にショートカットから再起動した際、ちらつきなくメインウィンドウを復元します。
- **アプリ内更新通知の 5 言語対応を強化**：現在の表示言語に一致する更新履歴のみを正確に抽出し、インストーラー版／ポータブル版へ分かりやすく案内します。
- **配布ファイルを整理**：Release 添付をインストーラー・ポータブル ZIP・`SHA256SUMS.txt` の 3 点に統一しました。

**ダウンロードと検証**
- **インストーラー版（おすすめ）**：`Klara_v1.4.6_Setup.exe`（Windows 設定から無損失アンインストール対応）
- **ポータブル ZIP 版**：`Klara_v1.4.6_Win64.zip`（展開して即実行、無損失 `Uninstall.exe` 同梱）
- 両パッケージに DeepFilterNet3 モデル・公式プリセット 6 種を同梱し、GitHub Actions 公開ビルドと `SHA256SUMS.txt` を付属しています。

---

## 한국어

**Klara v1.4.6 — 안정성 수정 및 개선**

- **최소화 시 강제 종료 수정**: 창 우측 상단 최소화 버튼 클릭 시 렌더링 도중 UI 컨텍스트가 해제되며 발생하던 크래시를 근본 해결하고 프레임 재진입 보호 가드를 추가했습니다.
- **절전 복귀 및 GPU 리셋 자동 복구**: DirectX 11 장치 손실이나 드라이버 리셋을 감지해 검은 화면 없이 안전하게 복구합니다.
- **중복 실행 시 매끄러운 창 복원**: 트레이에 숨겨진 상태에서 아이콘을 다시 실행하면 깜빡임 없이 메인 창을 부드럽게 엽니다.
- **앱 내 5개 언어 업데이트 안내 개선**: 현재 인터페이스 언어에 맞는 업데이트 내역만 정확히 표시하고 설치 버전/포터블 버전 다운로드를 안내합니다.
- **릴리스 파일 정리**: 설치 파일, 포터블 ZIP, `SHA256SUMS.txt` 3가지만 깔끔하게 제공합니다.

**다운로드 및 검증**
- **설치 버전(추천)**: `Klara_v1.4.6_Setup.exe` (Windows 설정에서 무손실 제거 지원)
- **포터블 ZIP 버전**: `Klara_v1.4.6_Win64.zip` (압축 해제 후 바로 실행, 무손실 `Uninstall.exe` 포함)
- 두 버전 모두 DeepFilterNet3 모델과 공식 프리셋 6종을 포함하며 GitHub Actions 공개 빌드 및 `SHA256SUMS.txt`를 제공합니다.
