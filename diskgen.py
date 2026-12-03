filename = input("Enter disk image file to edit... ")

# Use "r+b" to open for reading and writing in binary mode
with open(filename, "r+b") as f:
    # 1. Read the first sector to verify it's a disk image
    f.seek(0)
    boot_sector = f.read(512)
    print(f"Successfully opened {filename}. First 3 bytes: {boot_sector[:3].hex()}")

    # 2. Write your custom directory to Sector 1
    # Offset 512 is the start of Sector 1
    print("Writing custom directory to Sector 1...")
    
    # Create a 512-byte buffer filled with zeros
    directory = bytearray(512)
    
    # Entry 0: "TEST    TXT"
    name = b"TEST    TXT"
    directory[0:11] = name   # Filename
    directory[11] = 0        # Track 0
    directory[12] = 2        # Sector 2
    directory[13] = 1        # Size (1 sector)
    
    # Write it to the disk image at offset 512
    f.seek(512)
    f.write(directory)
    print("Directory written!")

    # 3. Write a test text file to Sector 2
    # Offset 1024 is the start of Sector 2
    print("Writing test file to Sector 2...")
    text_data = b"Hello from the floppy disk!\r\n\0" # Null terminator is crucial!
    
    # Create a 512-byte buffer
    file_buffer = bytearray(512)
    file_buffer[0:len(text_data)] = text_data
    
    f.seek(1024)
    f.write(file_buffer)
    print("File written!")

print("Disk image generation complete!")
