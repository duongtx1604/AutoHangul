<div align="center">

# AutoHangul

**Luôn tự động bật chế độ gõ Hangul (`가`) ngay khi chuyển sang tiếng Hàn trên Windows 10/11.**
C thuần Win32 · ~165 KB Portable · 0% CPU khi chờ · Phản hồi < 2 ms · Icon chuẩn Windows 11

[![Latest release](https://img.shields.io/github/v/release/duongtx1604/AutoHangul?sort=semver&label=download)](https://github.com/duongtx1604/AutoHangul/releases/latest)
![Windows 10/11](https://img.shields.io/badge/Windows-10%20%2F%2011-0078d4)
![Pure Win32 C](https://img.shields.io/badge/built%20with-Pure%20Win32%20C-555555)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

[**⬇ Tải AutoHangul.exe**](https://github.com/duongtx1604/AutoHangul/releases/latest) · [English README](README.md)

![AutoHangul](docs/hero.png)

</div>

---

## Vấn đề thường gặp khi gõ nhiều bộ gõ chung với tiếng Hàn

Khi bạn dùng **Tiếng Hàn (`한국어` — Microsoft IME)** song song với **Tiếng Việt (Telex/VNI)**, **Tiếng Nhật**, **Tiếng Trung**, hoặc **Tiếng Anh** trên Windows 10/11:
- Bạn đang gõ tiếng Hàn, bấm `Right Alt` (`한/영`) để gõ tạm tiếng Anh (`A`).
- Sau đó bấm `Left Alt + Shift` (hoặc `Win + Space`) sang tiếng Việt / ngôn ngữ khác.
- Khi bấm `Left Alt + Shift` quay lại tiếng Hàn, **Windows vẫn giữ nguyên chế độ `A` (tiếng Anh)** thay vì `가` (Hangul), khiến bạn gõ nhầm và phải bấm thêm `Right Alt` mỗi lần.

## AutoHangul giải quyết triệt để

- **Tự động chuyển ngay sang `가` (< 2 ms):** Mỗi khi bạn bấm `Left Alt + Shift`, `Ctrl + Shift` (tự nhận diện theo cấu hình Windows) hoặc `Win + Space` sang tiếng Hàn, AutoHangul ép ngay bộ gõ sang Hangul (`가`) nhanh tới mức không thể cảm nhận độ trễ. Có sẵn cờ `--diag` để kiểm tra cấu hình phím tắt, `HKL`, timer và độ trễ hook trên từng máy.
- **Tùy chọn đổi ngôn ngữ 1 phím bằng `Right Alt` (`Right Alt switches language`):** Bạn có thể giữ mặc định (`Right Alt` đổi `가 ↔ A`), **hoặc bật tùy chọn này** trong menu khay hệ thống để bấm **`Right Alt`** chuyển thẳng giữa **Tiếng Hàn (`가`) ↔ Tiếng Việt / ngôn ngữ khác** giống hệt `Left Alt + Shift` chỉ bằng 1 phím duy nhất!
- **Viết bằng C thuần Win32:** Siêu nhẹ (~165 KB, RAM riêng chỉ ~2.6 MB), không cần cài .NET hay AutoHotkey, **0% CPU khi chờ**, 100% offline.
- **Icon đơn sắc chuẩn Windows 11:** Chữ `가` tối giản đồng bộ với các icon hệ thống của Windows 11, có thêm gạch chân xanh để không nhầm với biểu tượng `가` của chính bộ gõ Windows. Tự chuyển màu tối khi dùng Light Mode; khi tạm dừng, gạch chân chuyển xám kèm nét gạch chéo.
- **100% Portable, KHÔNG ghi Registry hệ thống:** Mọi tùy chọn lưu trong file `AutoHangul.ini` ngay cạnh `AutoHangul.exe`; tự khởi động dùng shortcut chuẩn trong thư mục `Startup` (`AutoHangul.lnk`), tự đồng bộ nếu di chuyển thư mục và tự phục hồi sau khi máy ngủ (Sleep) hoặc khóa màn hình (Lock).
- **Bộ kiểm thử 6 tầng:** tầng 1–5 chạy tự động trên CI (`scripts\test_all.bat`): Unit (23), Error/Contract (6), Integration trên mã thật (11), Performance (3), Smoke/Regression (9). Tầng 6 gõ phím thật trên Win32 Edit, RichEdit50W (TSF) và Edge/Chrome, chạy thủ công bằng `scripts\test.bat`.

## Cách sử dụng

1. Tải **`AutoHangul.exe`** từ mục [**Releases**](https://github.com/duongtx1604/AutoHangul/releases/latest) và chạy trực tiếp (không cần cài đặt).
2. Bấm chuột phải vào biểu tượng **`가`** có gạch chân xanh ở khay hệ thống (System Tray):
   - **Active (Auto Hangul):** Bật / tạm dừng (hoặc nhấp đúp vào icon).
   - **Right Alt switches language:** Tùy chọn biến phím `Right Alt` thành phím đổi ngôn ngữ (`Hàn 가 ↔ Việt`) giống `Left Alt + Shift`. Với bố cục có `AltGr` (Đức, Pháp…), chạm nhanh riêng phím này để đổi; tổ hợp `AltGr` vẫn gõ ký tự như thường.
   - **Start with Windows:** Tự khởi động cùng Windows. Nếu bạn đã tắt AutoHangul trong Task Manager thì Windows vẫn chặn; AutoHangul sẽ mở **Settings > Apps > Startup** để bạn bật lại.
   - **Exit:** Thoát hoàn toàn.

## Tự biên dịch từ mã nguồn

Cần Visual Studio 2019/2022 (có C++ x64 Build Tools):

```bat
scripts\build.bat
```

File đầu ra nằm tại `build\AutoHangul.exe`.

## Giấy phép

MIT License — xem [LICENSE](LICENSE). Phát triển bởi **Duong Truong** ([@duongtx1604](https://github.com/duongtx1604)).
