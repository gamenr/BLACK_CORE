BLACK//CORE - Phase 1 Registry Error Handling Patch

ไฟล์ในชุดนี้:
- src/tweaks.cpp

การแก้ไข:
1) ReadVal แยกสถานะอ่าน Registry ไม่สำเร็จออกจากกรณีไม่มี Key/Value
2) ตรวจผล RegQueryValueExW รอบอ่านข้อมูลจริง และตรวจขนาด/ชนิดข้อมูล
3) ปฏิเสธ Registry type ที่ไม่รองรับ แทนการตีความว่าไม่มีค่า
4) WriteVal ตรวจ read-after-write หลัง RegSetValueExW
5) DeleteVal ตรวจ read-after-delete และไม่ถือว่า access error คือการลบสำเร็จ
6) Apply หยุดด้วย REGISTRY_READ_FAILED หากอ่านค่าก่อน Snapshot ไม่สำเร็จ
7) Policy Catalog แสดง read_error แทน not_configured เมื่ออ่าน Registry ไม่ได้

วิธีใช้:
- สำรอง src/tweaks.cpp เดิม
- นำไฟล์ src/tweaks.cpp จากชุดนี้ไปแทนไฟล์เดิม
- Build ใหม่ด้วย: cmake --build build --config Release --clean-first
- ทดสอบบนเครื่อง Windows ด้วยสิทธิ์ Standard User และ Administrator

ข้อจำกัด:
- เป็น Source Patch เท่านั้น ยังไม่ได้ Build ด้วย MSVC ในสภาพแวดล้อมนี้
- ยังไม่ได้ทดสอบ Registry integration / rollback บน Windows จริง
- อย่าถือว่า Phase 1 ผ่านทั้งหมดจนกว่าจะทดสอบ runtime ตามรายการ QA
