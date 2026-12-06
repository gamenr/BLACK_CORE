# BLACK//CORE — งานที่เพิ่มตามหัวข้อ "4. สิ่งที่ต้องพัฒนาเพิ่ม"

## ไฟล์ใหม่ / ที่แก้
- ใหม่ (portable, มี unit test): catalogmeta.hpp, compat.hpp, diaglogic.hpp, benchmark.hpp, backuplogic.hpp, dnsproto.hpp
- ใหม่ (Windows): network.cpp/.hpp, bench.cpp/.hpp, profiles.cpp/.hpp, bridge.cpp/.hpp
- แก้: tweaks.cpp/.hpp (Service ops + catalog/policy/recovery/backup import), diagnostics.cpp (CPU/GPU/Services/Compat), util.hpp (GetBuildInfo), txstore.hpp (prune "finished"), main.cpp (dnsBenchmark + ต่อ Bridge_Sync)
- ต้องเพิ่มใน build: network.cpp bench.cpp profiles.cpp bridge.cpp  | ลิงก์: ws2_32 iphlpapi (network.cpp มี pragma สำหรับ MSVC)

## คำสั่ง bridge ใหม่ (JS -> C++)
| cmd | args | ผล |
|---|---|---|
| getCompat | - | build/edition + report ต่อ tweak (supported, minBuild, gpedit) |
| getCatalog | - | Registry database: path/type/target/current/Windows default/source/documented/ADMX |
| getPolicyCatalog | - | ADMX file+policy, state (not_configured / applied_by_app / set_externally_*), conflict |
| getDiagnostics | - | CPU: boostModeName, prioritySeparationDecoded, findings · GPU: nvidia(NVML), findings · Services: verdict |
| getServices | - | Service Manager view + dependency detection |
| getNetwork | - | adapters, TCP/IP values, driver keywords, findings (read-only) |
| dnsBenchmark | - | async ~10-20s, public + system DNS, fastest.worthSwitching |
| getRecovery | - | pending transactions (error, attempts) · ใช้ `recover` เดิมเพื่อ retry |
| listBackups / inspectBackup / restoreBackup | name | ตรวจ checksum, dry-run plan, restore ผ่าน engine เดิม + safety export ก่อน |
| benchCaptures / openCaptures | - | ไฟล์ CSV ใน %LOCALAPPDATA%\BLACK_CORE\captures |
| benchAnalyze | file, label | avg FPS, 1% low, 0.1% low, frame time, stutters; แท็ก tweak ที่เปิดอยู่ |
| benchRuns / benchCompare | a, b | A/B + within_noise (<3%) + tweak ที่ต่างกัน |
| getProfiles / previewProfile / applyProfile / revertProfile | profile, optional | FiveM, Valorant |

Tweak ใหม่: svc_diagtrack, svc_sysmain (เปลี่ยน start type เท่านั้น, ต้อง admin, ไม่ทำถ้ามี service ที่รันอยู่พึ่งพา)

## ยังไม่ได้ทำ / ข้อจำกัด
- โฟลเดอร์ web (UI) ไม่อยู่ใน src.rar จึงยังไม่มีหน้าจอสำหรับคำสั่งใหม่
- NVIDIA Profile (DRS/NVAPI แก้ค่าโปรไฟล์) ไม่ได้ทำ: ทำได้แค่อ่าน NVML (พลังงาน/คล็อก/throttle)
- DNS: วัดผลอย่างเดียว ยังไม่มีปุ่มเปลี่ยน DNS / TCP tweak / adapter tweak
- Benchmark: วิเคราะห์ไฟล์ capture (PresentMon/CapFrameX) ไม่ได้ดักเฟรมจากเกมเอง
- ยังไม่ได้รันบน Windows จริง (ดูผลทดสอบในคำตอบ)
