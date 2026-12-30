BLACK//CORE Phase A2 patch

นำไฟล์ในโฟลเดอร์ src และ web ไปวางทับไฟล์ที่ path เดียวกันในโปรเจกต์ BLACK_CORE เดิม

ไฟล์ที่แก้:
- src/updater.cpp
- web/launcher.js

จากนั้นเปิด PowerShell ที่ root โปรเจกต์ แล้วรัน:
cmake --build build-msvc --config Release --parallel

หมายเหตุ: portable tests และ JavaScript syntax ผ่านในสภาพแวดล้อมที่จัดทำ patch แต่ยังต้อง build/test บน Windows ก่อน merge หรือ release
รายละเอียดอยู่ใน PHASE_A2_DOWNLOAD_PROGRESS_CANCEL_REPORT_TH.md
