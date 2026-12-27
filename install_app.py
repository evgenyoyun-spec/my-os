import struct

with open("app.bin", "rb") as f:
    app_data = f.read().ljust(512, b'\x00')[:512]

with open("os-image.bin", "r+b") as img:
    # 1. Формируем таблицу файлов MyFS для 100-го сектора (смещение 100 * 512)
    magic = struct.pack("<I", 0x4D594653) # "MYFS"
    header = magic + b'\x00' * 60
    
    # Запись №0: имя "app.bin", размер, сектор 101, used = 1
    name = b"app.bin".ljust(32, b'\x00')
    entry0 = name + struct.pack("<IIB", len(app_data), 101, 1) + b'\x00' * 23
    
    # Остальные 6 пустых слотов (сектора 102..107)
    empty_entries = b""
    for s in range(102, 108):
        empty_entries += b'\x00' * 32 + struct.pack("<IIB", 0, s, 0) + b'\x00' * 23
        
    img.seek(100 * 512)
    img.write(header + entry0 + empty_entries)
    
    # 2. Записываем сам машинный код app.bin в 101-й сектор!
    img.seek(101 * 512)
    img.write(app_data)

print("Successfully installed 'app.bin' onto MyFS disk image!")

