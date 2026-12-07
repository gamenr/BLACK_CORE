BLACK//CORE Phase 1 patch — History / Transaction durability

ไฟล์ที่แก้:
  src/tweaks.cpp

วิธีใช้:
1. สำรอง src/tweaks.cpp เดิมก่อน
2. นำไฟล์ src/tweaks.cpp จากชุดนี้ไปแทนไฟล์เดิมในโปรเจกต์
3. Build บน Windows ด้วย MSVC/CMake
4. ทดสอบ Apply, Revert, Revert All และการกู้คืน pending transaction

การเปลี่ยนแปลง:
- ตรวจผล SetStatus และ SaveHist ก่อนรายงาน Apply/Revert สำเร็จ
- Apply ที่บันทึกสถานะ applied ไม่สำเร็จ จะพยายาม Restore snapshot ทันที
- Revert จะเขียนสถานะ pending ลง history ก่อนเริ่ม Restore (write-ahead)
- หาก Revert หรือการบันทึกสถานะสุดท้ายล้มเหลว จะคงสถานะ pending เพื่อให้ Recovery ลองใหม่
- คงชื่อ API และโครงสร้าง UI เดิม

ข้อจำกัดการตรวจสอบ:
- ยังไม่ได้ Build ด้วย MSVC บน Windows ในสภาพแวดล้อมนี้
- ยังไม่ได้รัน Registry integration tests หรือ crash-recovery tests
- Patch นี้แก้เฉพาะ History/Transaction handling ใน Phase 1 ไม่ได้ทำให้ Phase 1 ทั้งหมดผ่าน
