วิธีใช้: แตก zip นี้ทับโฟลเดอร์ BLACK_CORE เดิม (โครงสร้างโฟลเดอร์ตรงกัน) แล้ว build ใหม่ด้วย .\build.ps1

ไฟล์ใหม่: src/fivemqos.hpp, src/network_qos.cpp, tests/fivemqos_test.cpp
ไฟล์ที่แก้: src/network.hpp, src/bridge.cpp, CMakeLists.txt, run_tests.sh, web/index.html, web/app.js, web/i18n.js, tests/ui/mock-bridge.js, README.md, CHANGES.md

หลัง build: เปิดโปรแกรมด้วย Run as administrator -> หน้า Network -> การ์ด "FiveM traffic priority" -> SCAN FILES -> APPLY
ตรวจผลใน PowerShell (admin):  Get-NetQosPolicy -PolicyStore localhost | Where Name -like 'BLACKCORE_FiveM_*'
