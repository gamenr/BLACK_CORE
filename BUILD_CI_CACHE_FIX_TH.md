# BLACK//CORE — แก้ปัญหา GitHub Actions / CMake Cache

## สาเหตุ

Repository เดิมมีการ track โฟลเดอร์ `build-msvc/` ซึ่งเป็น output จาก CMake/MSBuild บนเครื่องพัฒนา รวมถึง `CMakeCache.txt` ที่บันทึก source directory เดิมไว้ เช่น `E:/Work/...` เมื่อ GitHub Actions checkout ไปยัง `D:/a/...` CMake จึงหยุดด้วยข้อความว่า cache และ source directory ไม่ตรงกัน

## สิ่งที่แก้

1. `build.ps1` ตรวจสอบ `CMAKE_HOME_DIRECTORY` ใน `build-msvc/CMakeCache.txt` ก่อน configure
2. หาก cache ชี้ไปยัง source directory คนละตำแหน่ง หรือไม่มีค่า source directory ที่ถูกต้อง จะลบเฉพาะ `build-msvc/` ซึ่งเป็น generated build output แล้ว configure ใหม่
3. Normalize `/` และ `\` ก่อนเปรียบเทียบ path และเปรียบเทียบแบบไม่แยกตัวพิมพ์เล็ก/ใหญ่ เพื่อรองรับ Windows
4. เพิ่ม `build-msvc/` ใน `.gitignore`
5. นำไฟล์ generated CMake/MSBuild ที่เคยถูก track ออกจาก repository เพื่อไม่ให้ GitHub Actions checkout cache เก่ากลับมาอีก

## วิธีใช้บน Windows

เปิด PowerShell ที่โฟลเดอร์โปรเจกต์ แล้วรัน:

```powershell
.\build.ps1
```

สคริปต์จะ restore WebView2, configure, build Release x64 และรัน CTest ตามลำดับ

## ขอบเขตการยืนยันผล

- `node --check web/app.js`: ผ่าน
- `node --check web/vfx.js`: ผ่าน
- `bash run_tests.sh`: portable tests ผ่านครบ 9 ชุด
- ยังไม่ได้รัน MSVC build หรือ GitHub Actions จริงในสภาพแวดล้อมนี้ จึงต้องยืนยันด้วย workflow หลัง push อีกครั้ง
