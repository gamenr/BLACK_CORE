# BLACK//CORE — Phase A2: Download Progress / Cancel

## สิ่งที่ตรวจพบในฐานโค้ดก่อนแก้

- Native Launcher มีคำสั่ง `download` และ `cancelDownload` อยู่แล้ว และส่ง progress event จาก worker thread ไปยัง WebView2 ผ่าน UI message queue
- Updater เดิมดาวน์โหลดแบบ streaming ลงไฟล์ `.part` พร้อมคำนวณ SHA-256 และย้ายเป็นไฟล์จริงหลังตรวจ checksum ผ่าน
- หน้า Launcher มี Progress Bar, ตัวเลขเปอร์เซ็นต์, ขนาดที่ดาวน์โหลด และความเร็ว รวมถึงปุ่ม Cancel อยู่แล้ว
- จุดที่ยังควร harden คือการยกเลิกระหว่างดาวน์โหลด checksum, การตอบสนองเมื่อ network read ค้าง, การ flush ไฟล์ก่อนปิด และสถานะ UI ระหว่างรอผลยกเลิก

## รายการแก้ไข

1. ส่ง cancellation token ไปยังการดาวน์โหลด `SHA256SUMS.txt` ด้วย ไม่จำกัดเฉพาะ asset ZIP
2. ตรวจ cancellation ก่อนเริ่ม request, หลังรับ checksum และหลังรับ asset
3. ลด receive timeout ของ WinHTTP เป็น 5 วินาที เพื่อให้การยกเลิกระหว่าง network stall กลับมาตรวจ token ได้เร็วขึ้น (ยังขึ้นกับพฤติกรรมของ WinHTTP/ระบบเครือข่าย)
4. ตรวจการสร้างโฟลเดอร์ปลายทางและรายงาน `DISK_ERROR` เมื่อสร้างไม่ได้
5. เรียก `FlushFileBuffers` ก่อนปิดไฟล์ที่ดาวน์โหลด และลบ `.part` เมื่อยกเลิกหรือเกิดข้อผิดพลาด
6. คำนวณ average speed fallback กรณีไฟล์เล็ก/ดาวน์โหลดเร็วเกินรอบ progress sampling
7. เพิ่มสถานะ UI `cancelling` และซ่อนปุ่ม Cancel ระหว่างรอผล พร้อมคงปุ่ม Cancel ในช่วง `verifying` ที่ transfer อาจยังไม่จบจริง

## ขอบเขตความปลอดภัยที่คงไว้

- URL ยังคงมาจาก GitHub Release API และผ่าน allowlist เดิม ไม่รับ URL จาก JavaScript
- SHA-256 ยังคงต้องตรงกับ checksum ที่เชื่อถือได้ก่อน promote `.part` เป็น ZIP ที่ verified
- ไฟล์ `.part` ถูกลบเมื่อ cancel/failure; ไฟล์ไม่ถูกทำเครื่องหมาย verified
- Download และ network operations ยังคงทำงานบน WorkerExecutor ไม่บล็อก UI thread
- ไม่เปลี่ยน Backup/Rollback หรือ Installer transaction

## ผลตรวจในสภาพแวดล้อมนี้

- `node --check web/launcher.js`: PASS
- `./run_tests.sh`: PASS — portable test ทั้ง 10 โปรแกรมผ่าน
- Windows/MSVC build และทดสอบ cancel กับ GitHub จริง: ยังไม่ได้รันในสภาพแวดล้อมนี้ ต้องยืนยันบน Windows ก่อน merge/release

## วิธีทดสอบบน Windows

1. แตก patch แล้วคัดลอก `src/updater.cpp` และ `web/launcher.js` ทับไฟล์เดิมในโฟลเดอร์โปรเจกต์
2. รัน `cmake --build build-msvc --config Release --parallel`
3. เปิด `BLACK_CORE_Launcher.exe` แล้วกด Download ตรวจว่าเปอร์เซ็นต์/MB/ความเร็วขยับต่อเนื่อง
4. กด Cancel ระหว่างดาวน์โหลด ตรวจว่ากลับสู่สถานะ Available และไม่มีไฟล์ `.part` ค้างใน `updates/<version>/`
5. ทดลองยกเลิกขณะรับ checksum และทดสอบ network ที่ช้า/หลุด
6. ดาวน์โหลดจนจบ ตรวจ SHA-256 และยืนยันว่าปุ่ม Install แสดงเฉพาะหลัง verified สำเร็จ
7. รัน `BLACK_CORE_Launcher.exe --selftest` และ CTest/portable tests อีกครั้ง

**สถานะ:** A2 source hardening เสร็จใน patch นี้; ยังไม่ถือว่า Windows integration PASS จนกว่าจะ build และทดสอบจริงบนเครื่อง Windows
