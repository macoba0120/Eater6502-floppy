from py65.devices.mpu65c02 import MPU
import queue
import sys
import threading
import msvcrt
import time
import ctypes
import sys

# Enable ANSI escape sequences on Windows 10+
if sys.platform == "win32":
    kernel32 = ctypes.windll.kernel32
    # Get the standard output handle
    handle = kernel32.GetStdHandle(-11)
    # Get the current console mode
    mode = ctypes.c_uint32()
    kernel32.GetConsoleMode(handle, ctypes.byref(mode))
    # Enable ENABLE_VIRTUAL_TERMINAL_PROCESSING (0x0004)
    kernel32.SetConsoleMode(handle, mode.value | 0x0004)

class VirtualACIA:
    def __init__(self):
        self.rx_queue = queue.Queue()
        self.running = True

        threading.Thread(target=self.keyboard_listener, daemon=True).start()

    def keyboard_listener(self):
        while self.running:
            if msvcrt.kbhit():
                char = msvcrt.getch()
                if char == b'\xe0': # Arrow keys
                    char2 = msvcrt.getch()
                    # Translate to ANSI Escape Sequences
                    if char2 == b'H': # Up
                        self.rx_queue.put(27); self.rx_queue.put(ord('[')); self.rx_queue.put(ord('A'))
                    elif char2 == b'P': # Down
                        self.rx_queue.put(27); self.rx_queue.put(ord('[')); self.rx_queue.put(ord('B'))
                    elif char2 == b'M': # Right
                        self.rx_queue.put(27); self.rx_queue.put(ord('[')); self.rx_queue.put(ord('C'))
                    elif char2 == b'K': # Left
                        self.rx_queue.put(27); self.rx_queue.put(ord('[')); self.rx_queue.put(ord('D'))
                    continue
                elif char == b'\x00':
                    msvcrt.getch() # Consume function keys
                    continue
                try:
                    ascii_val = char[0]
                    if ascii_val == 13:
                        self.rx_queue.put(13)
                    else:
                        self.rx_queue.put(ascii_val)
                except Exception:
                    pass
            time.sleep(0.01)

    def read_reg(self, addr):
        offset = addr - 0x5000
        if offset == 0:
            if not self.rx_queue.empty(): return self.rx_queue.get()
            return 0x00
        elif offset == 1:
            status = 0x10
            if not self.rx_queue.empty(): status |= 0x08
            return status
        return 0x00

    def write_reg(self, addr, val):
        offset = addr - 0x5000
        if offset == 0:
            if val == 13: 
                sys.stdout.buffer.write(b'\r\n')
            else: 
                sys.stdout.buffer.write(bytes([val]))
            sys.stdout.buffer.flush()

class VirtualDrive:
    def __init__(self, disk_bytes):
        self.disk = disk_bytes
        self.head_pos = 0
        self.regs = {'track': 0, 'sector': 0, 'data': 0}
        self.status = 0x00
        self.bytes_left = 0
        self.is_writing = False
        
        # Geometry for 1.44MB
        self.sectors_per_track = 18
        self.bytes_per_sector = 512

    def get_offset(self, track, sector):
        return ((track * self.sectors_per_track) + (sector - 1)) * self.bytes_per_sector

    def read_reg(self, addr):
        offset = addr - 0x4000
        if offset == 0: 
            return self.status # Read Status Register
            
        elif offset == 1: 
            return self.regs['track']
            
        elif offset == 2: 
            return self.regs['sector']
            
        elif offset == 3: # Data Register Read
            if not (self.status & 0x02): # If DRQ is not set, return garbage
                return 0xFF
                
            byte_to_return = self.regs['data']
            self.bytes_left -= 1
            
            if self.bytes_left > 0:
                self.head_pos += 1
                self.regs['data'] = self.disk[self.head_pos]
                self.status |= 0x02 # Keep DRQ high
            else:
                # Sector finished
                self.status &= ~0x02 # Clear DRQ
                self.status &= ~0x01 # Clear Busy
                
            return byte_to_return
            
        return 0xFF

    def write_reg(self, addr, val):
        offset = addr - 0x4000
        
        if offset == 0: # Command Register
            # Extract the base command (Bits 7-4)
            cmd = val & 0xF0
            
            # 1. Type I Commands (Restore, Seek, Step)
            if cmd == 0x00: # Restore
                self.regs['track'] = 0
                self.status = 0x00 # Clear Busy, clear errors
                
            elif cmd == 0x10: # Seek
                self.regs['track'] = self.regs['data']
                self.status = 0x00 # Simplified: instantly seek
                
            # 2. Type II Commands (Read/Write Sector)
            elif cmd == 0x80: # Read Sector
                self.status = 0x01 # Set Busy
                self.is_writing = False
                
                # Calculate where in the disk image this sector is
                self.head_pos = self.get_offset(self.regs['track'], self.regs['sector'])
                
                # Simulate finding the ID field and Data Address Mark
                self.bytes_left = self.bytes_per_sector
                self.regs['data'] = self.disk[self.head_pos]
                self.status |= 0x02 # Set DRQ (First byte ready)
                
            elif cmd == 0xA0: # Write Sector
                self.status = 0x01 # Set Busy
                self.is_writing = True
                self.head_pos = self.get_offset(self.regs['track'], self.regs['sector'])
                
                # Note: Real WD1772 waits for the first byte to be written
                # before setting Write Gate. We simulate that by waiting for DRQ.
                self.bytes_left = self.bytes_per_sector
                self.status |= 0x02 # Set DRQ (Ready for first byte)
                
        elif offset == 1: 
            self.regs['track'] = val
            
        elif offset == 2: 
            self.regs['sector'] = val
            
        elif offset == 3: # Data Register Write
            if self.is_writing and (self.status & 0x02):
                self.disk[self.head_pos] = val
                self.head_pos += 1
                self.bytes_left -= 1
                
                if self.bytes_left == 0:
                    self.status &= ~0x02 # Clear DRQ
                    self.status &= ~0x01 # Clear Busy
                    self.is_writing = False
            elif not self.is_writing:
                self.regs['data'] = val
# ==========================================
# THE FIX: Custom Memory Map Class
# ==========================================
class SystemMemory(list):
    def __init__(self, fdc, uart):
        super().__init__([0] * 0x10000) # Initialize 64K of zeros
        self.fdc = fdc
        self.uart = uart

    def __getitem__(self, addr):
        if 0x4000 <= addr < 0x4004: return self.fdc.read_reg(addr)
        if 0x5000 <= addr < 0x5004: return self.uart.read_reg(addr)
        return super().__getitem__(addr)

    def __setitem__(self, addr, val):
        if 0x4000 <= addr < 0x4004: self.fdc.write_reg(addr, val)
        elif 0x5000 <= addr < 0x5004: self.uart.write_reg(addr, val)
        else: super().__setitem__(addr, val)

# ==========================================
# Setup
# ==========================================
import os

# Load the disk image (or create a dummy one if it doesn't exist)
disk_filename = "disk.img"
if not os.path.exists(disk_filename):
    print(f"{disk_filename} not found. Generating a blank 1.44MB disk...")
    # Create a blank 1.44MB disk (2880 sectors * 512 bytes)
    disk_data = bytearray(1440 * 1024)
    
    # Put a tiny test program at Sector 1 (Offset 0)
    # LDA #'H' (A9 48), STA $00 (85 00), LDA #'i' (A9 69), STA $01 (85 01)
    test_prog = [0xA9, 0x48, 0x85, 0x00, 0xA9, 0x69, 0x85, 0x01, 0x4C, 0x08, 0x08]
    disk_data[0:len(test_prog)] = test_prog
    
    # Add the boot signature at the end of Sector 1
    disk_data[0x01FE] = 0x55
    disk_data[0x01FF] = 0xAA
    
    with open(disk_filename, "wb") as f:
        f.write(disk_data)
    print("Disk image created.")
else:
    with open(disk_filename, "rb") as f:
        disk_data = bytearray(f.read())
    print(f"Disk image loaded ({len(disk_data)} bytes).")

# Instantiate the virtual drive with the disk data
fdc = VirtualDrive(disk_data)
uart = VirtualACIA()

# Create the custom memory map and hand it to py65
mem = SystemMemory(fdc, uart)
cpu = MPU(memory=mem)

# Load the OS (last 256 bytes of the 32K file into 0xFF00)
try:
    # In your Python loader script:
    with open("os.bin", "rb") as f:
        os_data = f.read()

    # Find the first non-zero byte (the actual start of code)
    start_index = 0
    while start_index < len(os_data) and os_data[start_index] == 0:
        start_index += 1
    os_data = os_data[start_index:]

    if len(os_data) >= 3 and os_data[0] == 0x4C and os_data[1] == 0xFF and os_data[2] == 0xFF:
        print("Stripping 3-byte JMP $FFFF header...")
        os_data = os_data[3:]
        start_index = 0
        while start_index < len(os_data) and os_data[start_index] == 0:
            start_index += 1
        os_data = os_data[start_index:]

    # Load from the first non-zero byte at $8000
    for i, byte in enumerate(os_data):
        mem[0x8000 + i] = byte

    print(f"Loaded {len(os_data) - start_index} bytes starting at offset {start_index}.")
except FileNotFoundError:
    print("ERROR: os.bin not found!")
    exit()

# Set vectors
mem[0xFFFC] = 0x00
mem[0xFFFD] = 0xFF
mem[0xFFFE] = 0x00
mem[0xFFFF] = 0xFF

# Set CPU state
cpu.sp = 0xFF  # Initialize Stack Pointer to top of Page 1
cpu.pc = 0x8000 # Start the OS

print("Starting the OS...\n")

# Run
try:
    while True:
        cpu.step()
        # print(f"[PC: {cpu.pc:04X}]") # Uncomment if you need to debug PC
except KeyboardInterrupt:
    print("\nEmulation stopped.")
    print("Saving disk image...")
    with open(disk_filename, "wb") as f:
        f.write(fdc.disk)
    print("Disk image saved successfully!")
