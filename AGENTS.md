# Hub 開發指引

日常開發只需執行 `build.bat`，它會編譯開發版並自動測試。

需要檢查畫面或操作時，開啟 `build\local\Release\Nyavette Hub Dev.exe`。保留使用者正在使用的正式版和工具。

只有明確需要驗證正式版時才執行 `build.bat release`。GitHub Actions 在 main 上負責正式版建置、完整測試和發布。
