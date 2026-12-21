# BLACK//CORE — Phase B: Resource Optimization v1

## เป้าหมาย
ลดงาน CPU/GPU และ allocation ของ BLACK//CORE เอง โดยรักษาข้อมูล telemetry, UI behavior และความปลอดภัยของ Registry/Backup/Rollback/Network Engine

## รายการปรับปรุง

### 1) Native Telemetry (`src/telemetry.cpp/.hpp`)
- เพิ่ม reusable PDH scratch buffer ใช้ร่วมกันระหว่าง GPU/VRAM counter reads แทนการสร้าง `std::vector<BYTE>` ใหม่ทุกครั้งที่ snapshot ถูกเรียก
- Cache ข้อมูลคงที่ของ CPU, OS, Edition, architecture, HAGS และจำนวน core ต่อ process
- Refresh Power Plan และ Adapter inventory ทุก 15 วินาที แทนการเรียก Windows API ทุก telemetry tick
- เลิก QueryInterface `IDXGIAdapter3` ที่ไม่ได้ใช้งานและไม่ได้ถูก Release (ลด COM resource ที่ไม่จำเป็น)
- เพิ่ม `Telemetry_Shutdown()` เพื่อปิด PDH query และคืน buffer เมื่อโปรแกรมปิด

### 2) UI Telemetry (`web/app.js`)
- ดึง `getTelemetry` เฉพาะหน้า Overview ซึ่งเป็นหน้าที่แสดงกราฟและ metric เหล่านี้
- เมื่อเปลี่ยนกลับหน้า Overview จะดึง snapshot ทันที
- เมื่อกลับจากการซ่อนหน้าต่าง จะ refresh ใหม่
- ใช้ `finally` คืนสถานะ polling แม้ RPC จะเสร็จหลังเปลี่ยนหน้า/ซ่อนหน้าต่าง เพื่อป้องกัน polling ค้าง

### 3) WebGL Background (`web/vfx.js`)
- โหมด Auto เริ่มที่ 30 FPS และความละเอียด 50% แทน 60 FPS / 75% เพื่อลด pixel workload
- โหมด High ยังคง 60 FPS, Medium 30 FPS, Low 20 FPS
- หยุด requestAnimationFrame เมื่อหน้าต่างถูกซ่อน, Motion Off หรือถูก pause และเริ่มใหม่เมื่อกลับมา

### 4) ขอบเขตที่ไม่เปลี่ยน
- ไม่แก้ Registry values, tweak catalog หรือ apply/revert behavior
- ไม่แก้ Backup, transaction store หรือ rollback logic
- ไม่แก้ Network configuration / DNS / TCP behavior
- ไม่เปลี่ยนรูปแบบ JSON ของ `getTelemetry`

## การตรวจสอบ
- `node --check web/app.js` — ผ่าน
- `node --check web/vfx.js` — ผ่าน
- `bash run_tests.sh` — portable tests ผ่านครบ 9 ชุด
- ยังไม่ได้ Build ไฟล์ Windows หลังแพตช์นี้ด้วย MSVC ในสภาพแวดล้อมนี้ จึงต้องยืนยันด้วย `build.ps1` บน Windows ก่อนถือว่า Phase B ผ่านเต็มรูปแบบ

## ข้อแลกเปลี่ยน
Adapter inventory และชื่อ Power Plan อาจมีความล่าช้าสูงสุดประมาณ 15 วินาทีในการสะท้อนการเปลี่ยนแปลง ซึ่งเหมาะกับข้อมูลที่ไม่ได้จำเป็นต้องอ่านทุกวินาที
