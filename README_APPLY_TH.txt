วิธีใช้แพตช์ Phase B

1. แตก ZIP นี้ลงในโฟลเดอร์ BLACK_CORE (ให้เห็นโฟลเดอร์ phaseB_patch และไฟล์ apply_phaseB_patch.ps1 อยู่ใน root โปรเจกต์)
2. เปิด PowerShell ที่ root ของ BLACK_CORE
3. รัน: .\BLACK_CORE_phaseB_resource_optimization_v1\apply_phaseB_patch.ps1
4. สคริปต์จะสำรองไฟล์เดิม 5 ไฟล์ไว้ใน .phaseB-backup_วันเวลา ก่อนคัดลอกไฟล์ใหม่
5. รัน: .\build.ps1
6. หาก Build + CTest ผ่าน ให้เปิด .\build-msvc\Release\BLACK_CORE.exe แล้วตรวจ Overview, เปลี่ยนหน้าไปมา, ซ่อน/แสดงหน้าต่าง และตั้ง Motion Off/Auto/High

หากต้อง Rollback ให้คัดลอกไฟล์จากโฟลเดอร์ .phaseB-backup_* กลับตำแหน่งเดิม
