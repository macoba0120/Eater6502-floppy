#include <stdint.h>

// ==========================================
// 1. Function Prototypes (Fixes "undeclared" errors)
// ==========================================
extern void os_putc(char c);
extern char os_getc(void);

typedef void (*CommandFunc)(char*);

void print(const char* str);
void read_sector(uint8_t track, uint8_t sector, uint8_t* buffer);
void get_line(char* buffer, int max_len);

// ==========================================
// 2. Global Buffers (Fixes "Too many local variables")
// ==========================================
uint8_t directory[512];
uint8_t file_buffer[512];
char input_buffer[64];
char formatted_name[11];
uint8_t empty_sector[512];
uint8_t dir_sector[512];

#define MAX_ROWS 24
#define MAX_COLS 40

char screen_buffer[MAX_ROWS][MAX_COLS];
int cursor_x = 0;
int cursor_y = 0;

int current_dir_track = 0;
int current_dir_sector = 2; // Start with the root directory

// ==========================================
// 3. Hardware Addresses
// ==========================================
#define ACIA_STATUS (*(volatile uint8_t*)0x5001)
#define FDC_CMD     (*(volatile uint8_t*)0x4000)
#define FDC_TRACK   (*(volatile uint8_t*)0x4001)
#define FDC_SECTOR  (*(volatile uint8_t*)0x4002)
#define FDC_DATA    (*(volatile uint8_t*)0x4003)

// ==========================================
// 4. Functions
// ==========================================
void print(const char* str) {
    while (*str) {
        os_putc(*str++);
    }
}

int get_key(void) {
    char c = os_getc();
    char c2, c3;
    
    if (c == 0) return 0; // No key pressed
    
    if (c == 27) { // ESC key
        // Wait a tiny bit for the next byte (to see if it's an arrow key)
        // In a real OS, we'd check the ACIA RX Full flag immediately.
        c2 = os_getc(); 
        if (c2 == '[') {
            c3 = os_getc();
            if (c3 == 'A') return 200; // Up
            if (c3 == 'B') return 201; // Down
            if (c3 == 'C') return 202; // Right
            if (c3 == 'D') return 203; // Left
        }
        return 27; // It was just ESC
    }
    
    return c; // Normal key
}

void read_sector(uint8_t track, uint8_t sector, uint8_t* buffer) {
    int i;
    FDC_DATA = track;
    FDC_CMD = 0x10;
    while ((FDC_CMD & 0x01) != 0);
    FDC_SECTOR = sector;
    FDC_CMD = 0x88;
    for (i = 0; i < 512; i++) {
        while ((FDC_CMD & 0x02) == 0);
        buffer[i] = FDC_DATA;
    }
}

void write_sector(uint8_t track, uint8_t sector, uint8_t* buffer) {
    int i;
    FDC_DATA = track;
    FDC_CMD = 0x10; // Seek
    while ((FDC_CMD & 0x01) != 0);
    
    FDC_SECTOR = sector;
    FDC_CMD = 0xA8; // Write Sector (with Motor On)
    
    for (i = 0; i < 512; i++) {
        while ((FDC_CMD & 0x02) == 0); // Wait for DRQ
        FDC_DATA = buffer[i];
    }
}

void get_line(char* buffer, int max_len) {
    int i = 0; // Declared at top
    char c;    // Declared at top
    
    while (i < max_len - 1) {
        c = os_getc();
        if (c == 0) continue;
        
        if (c == 13) {
            os_putc('\r');
            os_putc('\n');
            buffer[i] = 0;
            return;
        } else if (c == 8 || c == 127) {
            if (i > 0) {
                i--;
                os_putc(8);
                os_putc(' ');
                os_putc(8);
            }
        } else {
            buffer[i++] = c;
            os_putc(c);
        }
    }
}

void read_sectors(uint8_t start_track, uint8_t start_sector, uint8_t* buffer, uint8_t count) {
    uint8_t t = start_track;
    uint8_t s = start_sector;
    uint8_t i;
    uint16_t addr; // 16-bit address!
    
    for (i = 0; i < count; i++) {
        addr = (uint16_t)buffer + (i * 512);
        read_sector(t, s, (uint8_t*)addr);
        s++;
        if (s > 18) { s = 1; t++; }
    }
}

void write_sectors(uint8_t start_track, uint8_t start_sector, uint8_t* buffer, uint8_t count) {
    uint8_t t = start_track;
    uint8_t s = start_sector;
    uint8_t i;
    uint16_t addr; // 16-bit address!
    
    for (i = 0; i < count; i++) {
        addr = (uint16_t)buffer + (i * 512);
        write_sector(t, s, (uint8_t*)addr);
        s++;
        if (s > 18) { s = 1; t++; }
    }
}

char hex_to_char(uint8_t val) {
    if (val < 10) return '0' + val;
    return 'A' + (val - 10);
}

// Helper to format user input into the 11-byte directory format
void format_filename(char* dest, const char* src) {
    int i;
    int dot_pos = -1;
    
    // 1. Clear the destination buffer
    for (i = 0; i < 11; i++) dest[i] = ' ';
    
    // 2. Find the dot (if it exists)
    for (i = 0; src[i] != 0 && i < 9; i++) {
        if (src[i] == '.') {
            dot_pos = i;
            break;
        }
        dest[i] = src[i];
    }
    
    // 3. Copy the extension (if there was a dot)
    if (dot_pos != -1) {
        int j = 8; // Extension always starts at byte 8
        i = dot_pos + 1; // Start after the dot
        
        while (src[i] != 0 && j < 11) {
            // Convert to uppercase (optional but good practice)
            char c = src[i];
            if (c >= 'a' && c <= 'z') c -= 32;
            dest[j] = c;
            i++;
            j++;
        }
    }
    
    // 4. Convert the base name to uppercase
    for (i = 0; i < 8; i++) {
        if (dest[i] >= 'a' && dest[i] <= 'z') dest[i] -= 32;
    }
}

// Helper to compare filenames
int compare_name(uint8_t* dir_entry, const char* name) {
    int i;
    char name_buffer[11];
    format_filename(&name_buffer[0], name);
    for (i = 0; i < 11; i++) {
        if (dir_entry[i] != name_buffer[i]) return 0;
    }
    return 1;
}

void to_upper(char* str) {
    int i = 0;
    while (str[i] != 0) {
        if (str[i] >= 'a' && str[i] <= 'z') {
            str[i] = str[i] - 32; // Convert to uppercase
        }
        i++;
    }
}

void find_free_space(uint8_t* track, uint8_t* sector) {
    int i;
    int t, s;
    int found;
    int size;
    int j;
    
    // Start searching at Track 0, Sector 3 (since 1 and 2 are boot/dir)
    *track = 0;
    *sector = 3; 
    
    while (*track < 80) {
        found = 0;
        
        // Read the directory to see what's in use
        read_sector(0, 2, directory);
        
        for (i = 0; i < 512; i += 14) {
            if (directory[i] == 0) break; // End of directory
            
            // Get the track, sector, and size of this file
            t = directory[i + 11];
            s = directory[i + 12];
            size = directory[i + 13];
            
            // Check if our current target (*track, *sector) falls inside this file's block
            if (t == *track) {
                // If the file is on the same track, check if our sector is in its range
                if (*sector >= s && *sector < (s + size)) {
                    found = 1; // It's in use!
                    break;
                }
            }
        }
        
        if (!found) {
            return; // We found an empty slot!
        }
        
        // Move to the next sector
        (*sector)++;
        if (*sector > 18) {
            *sector = 1;
            (*track)++;
        }
    }
}

void cmd_cat(char* filename) {
    int i;
    int j; // Declared at top
    int k; // Declared at top
    uint8_t track;
    uint8_t sector;
    uint8_t size;
    uint8_t current_track;
    uint8_t current_sector;

    read_sector(0, 2, directory);

    for (i = 0; i < 512; i += 14) {
        if (directory[i] == 0) break;
        if (directory[i] == 0xE5) continue;
        
        if (compare_name(&directory[i], filename)) {
            track = directory[i + 11];
            sector = directory[i + 12];
            size = directory[i + 13];
            sector++;
            current_sector = sector;
            current_track = track;
            
            for (j = 0; j < size; j++) {
                read_sector(current_track, current_sector, file_buffer);
                for (k = 0; k < 512; k++) {
                    if (file_buffer[k] != 0) os_putc(file_buffer[k]);
                }
                current_sector++;
                if (current_sector > 18) { current_sector = 1; current_track++; }
            }
            print("\n");
            return;
        }
    }
    print("File not found.\n");
}

void cmd_dir(char* args) {
    int i;
    int j;

    read_sector(0, 2, directory);

    for(i = 0; i < 512; i += 14) {
        if (directory[i] == 0) break;
        if (directory[i] == 0xE5) continue;
        for(j = 0; j < 11; j++) {
            os_putc(directory[i+j]);
            if (j == 7) os_putc('.');
        }
        os_putc('\n');
    }
}

// Add these to your global variables
uint8_t text_buffer[2048]; // 4 sectors for the text file
int text_len = 0;

// Helper to move the cursor
void move_cursor(int x, int y) {
    char buf[10];
    // \x1b[y;xH
    os_putc(27); os_putc('[');
    
    // Convert y to string
    if (y >= 10) os_putc('0' + (y / 10));
    os_putc('0' + (y % 10));
    
    os_putc(';');
    
    // Convert x to string
    if (x >= 10) os_putc('0' + (x / 10));
    os_putc('0' + (x % 10));
    
    os_putc('H');
}

// Clear the screen
void clear_screen(void) {
    os_putc(27); os_putc('['); os_putc('2'); os_putc('J');
    os_putc(27); os_putc('['); os_putc('H');
}

void save_screen_to_buffer(void) {
    int y, x;
    int idx = 0;
    
    for (y = 0; y < MAX_ROWS; y++) {
        int last_char = -1;
        
        // Find the last non-space character on this line
        for (x = 0; x < MAX_COLS; x++) {
            if (screen_buffer[y][x] != ' ' && screen_buffer[y][x] != 0) {
                last_char = x;
            }
        }
        
        // Copy characters up to last_char
        for (x = 0; x <= last_char; x++) {
            if (idx < sizeof(text_buffer) - 1) {
                text_buffer[idx++] = screen_buffer[y][x];
            }
        }
        
        // Add newline (if we actually wrote something on this line)
        if (last_char >= 0) {
            if (idx < sizeof(text_buffer) - 1) text_buffer[idx++] = '\n';
        }
    }
    
    // Null terminate
    text_buffer[idx] = 0;
    text_len = idx;
}

void load_buffer_to_screen(void) {
    int i = 0;
    int y = 0;
    int x = 0;
    
    // Clear screen buffer
    for (y = 0; y < MAX_ROWS; y++) {
        for (x = 0; x < MAX_COLS; x++) {
            screen_buffer[y][x] = 0;
        }
    }
    
    y = 0;
    x = 0;
    i = 0;
    
    while (i < text_len && y < MAX_ROWS) {
        if (text_buffer[i] == '\r') {
            if (i + 1 < text_len && text_buffer[i + 1] == '\n') i++;
            y++;
            x = 0;
        } else if (text_buffer[i] == '\n') {
            y++;
            x = 0;
        } else {
            if (x >= MAX_COLS) {
                y++;
                x = 0;
            }
            if (y < MAX_ROWS) {
                screen_buffer[y][x++] = text_buffer[i];
            }
        }
        i++;
    }
}

int hex_nibble = 0; // 0 = high nibble, 1 = low nibble
int is_hex_mode = 0; // 0 = ASCII, 1 = HEX

uint8_t char_to_hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return 0;
}

void cmd_edit(char* filename) {
    int i, j;
    int file_found = 0;
    uint8_t track = 0, sector = 0;
    uint8_t size = 1;
    int key;
    int hex_nibble = 0;
    int display_x;
    int display_y;
    uint8_t b;
    int new_size = 1;

    clear_screen();
    print("--- WOS Editor ---\n");
    print("TAB: Hex/ASCII | ESC: Save & Quit\n");
    print("------------------\n");

    // 1. Clear the text buffer
    for (i = 0; i < 2048; i++) text_buffer[i] = 0;
    text_len = 0;

    // 2. Find the file
    read_sector(0, 2, directory);
    for (i = 0; i < 512; i += 14) {
        if (directory[i] == 0) break;
        if (compare_name(&directory[i], filename)) {
            track = directory[i + 11];
            sector = directory[i + 12];
            sector++;
            size = directory[i + 13];
            file_found = 1;
            
            if (size > 4) {
                print("File is too large for the editor.\n");
                return;
            }
            
            read_sectors(track, sector, text_buffer, size);
            
            // Calculate text_len
            text_len = 0;
            while (text_len < (size * 512) && text_buffer[text_len] != 0) {
                text_len++;
            }
            break;
        }
    }

    // 3. Load into 2D screen buffer
    load_buffer_to_screen();

    // 4. Draw the screen using screen_buffer!
    clear_screen();
    print("--- WOS Editor ---\n");
    print("TAB: Hex/ASCII | ESC: Save & Quit\n");
    print("------------------\n");
    for (i = 0; i < MAX_ROWS; i++) {
        for (j = 0; j < MAX_COLS; j++) {
            os_putc(screen_buffer[i][j]);
        }
        print("\n");
    }

    cursor_x = 0;
    cursor_y = 0;
    move_cursor(cursor_x + 1, cursor_y + 4);

    // 5. The Editor Loop (Writes to screen_buffer)
    while (1) {
        key = get_key();
        if (key == 0) continue;
        if (key == 27) break; // ESC

        display_x = cursor_x;
        display_y = cursor_y;
        
        if (key == 9) { // TAB
            is_hex_mode = !is_hex_mode;
            clear_screen();
            print("--- WOS Editor ---\n");
            print("TAB: Hex/ASCII | ESC: Save & Quit\n");
            print("------------------\n");
            for (i = 0; i < MAX_ROWS; i++) {
                for (j = 0; j < MAX_COLS; j++) {
                    b = screen_buffer[i][j];
                    if (is_hex_mode) {
                        os_putc(hex_to_char(b >> 4));
                        os_putc(hex_to_char(b & 0x0F));
                    } else {
                        if (b >= 32 && b < 127) os_putc(b);
                        else os_putc('.');
                    }
                }
                print("\n");
            }
            if (is_hex_mode) move_cursor((cursor_x * 2) + 1, cursor_y + 4);
            else move_cursor(cursor_x + 1, cursor_y + 4);
            continue;
        }

        // Arrow keys
        if (key == 200) { if (cursor_y > 0) cursor_y--; }
        else if (key == 201) { if (cursor_y < MAX_ROWS - 1) cursor_y++; }
        else if (key == 202) { if (cursor_x < MAX_COLS - 1) cursor_x++; }
        else if (key == 203) { if (cursor_x > 0) cursor_x--; }
        
        // Typing (writes to screen_buffer)
        else if (key >= 32 && key < 127) {
            if (is_hex_mode) {
                if ((key >= '0' && key <= '9') || (key >= 'A' && key <= 'F') || (key >= 'a' && key <= 'f')) {
                    uint8_t val = char_to_hex(key);
                    if (hex_nibble == 0) {
                        screen_buffer[cursor_y][cursor_x] = (screen_buffer[cursor_y][cursor_x] & 0x0F) | (val << 4);
                        hex_nibble = 1;
                    } else {
                        screen_buffer[cursor_y][cursor_x] = (screen_buffer[cursor_y][cursor_x] & 0xF0) | val;
                        hex_nibble = 0;
                        if (cursor_x < MAX_COLS - 1) cursor_x++;
                    }
                }
            } else {
                screen_buffer[cursor_y][cursor_x] = key;
                if (cursor_x < MAX_COLS - 1) cursor_x++;
            }
        }

        // Redraw the edited cell, even when typing advanced the cursor.
        b = screen_buffer[display_y][display_x];
        if (is_hex_mode) {
            move_cursor((display_x * 2) + 1, display_y + 4);
            os_putc(hex_to_char(b >> 4));
            os_putc(hex_to_char(b & 0x0F));
            move_cursor((cursor_x * 2) + (hex_nibble == 1 ? 2 : 1), cursor_y + 4);
        } else {
            move_cursor(display_x + 1, display_y + 4);
            if (b >= 32 && b < 127) os_putc(b);
            else os_putc('.');
            move_cursor(cursor_x + 1, cursor_y + 4);
        }
    }

    // 6. Save: Convert 2D screen_buffer back to 1D text_buffer
    save_screen_to_buffer();
    
    // Find the last non-zero byte to calculate new size
    for (i = 2047; i >= 0; i--) {
        if (text_buffer[i] != 0) {
            new_size = (i / 512) + 1;
            break;
        }
    }

    clear_screen();
    print("Saving file...\n");

    if (file_found) {
        write_sectors(track, sector, text_buffer, new_size);
        read_sector(0, 2, directory);
        for (i = 0; i < 512; i += 14) {
            if (compare_name(&directory[i], filename)) {
                directory[i + 13] = new_size;
                break;
            }
        }
        write_sector(0, 2, directory);
        print("File overwritten.\n");
    } else {
        find_free_space(&track, &sector);
        sector++;
        write_sectors(track, sector, text_buffer, new_size);
        read_sector(0, 2, directory);
        for (i = 0; i < 512; i += 14) {
            if (directory[i] == 0) {
                char name_buffer[11];
                format_filename(name_buffer, filename);
                for (j = 0; j < 11; j++) directory[i + j] = name_buffer[j];
                directory[i + 11] = track;
                directory[i + 12] = sector;
                directory[i + 13] = new_size;
                break;
            }
        }
        write_sector(0, 2, directory);
        print("New file created.\n");
    }
}

void cmd_help(char* args) {
    print("Available commands:\n");
    print("CAT <filename> - Display file contents\n");
    print("DIR - List directory contents\n");
    print("EDIT <filename> - Edit a file\n");
    print("HELP - Show this help message\n");
    print("RUN <filename> - Run a program\n");
    print("DEL <filename> - Delete a file\n");
    print("MKDIR <name> - Create a directory\n");
    print("CD <name> - Change directory\n");
    print("CDP - Move to parent directory\n");
}

// Put this at the top of your file, near your other typedefs
typedef void (*ProgramFunc)(void);

void cmd_run(char* args) {
    int i;
    uint8_t track, sector, size;
    int file_found = 0;
    ProgramFunc program; // Declared at the top!
    uint16_t load_addr = 0x2000;

    read_sector(0, 2, directory);
    for (i = 0; i < 512; i += 14) {
        if (directory[i] == 0) break;
        if (compare_name(&directory[i], args)) {
            if (directory[i+8] != 'B' || directory[i+9] != 'I' || directory[i+10] != 'N') {
                print("File is not a binary executable.\n");
                return;
            }
            track = directory[i + 11];
            sector = directory[i + 12];
            sector++;
            size = directory[i + 13];
            file_found = 1;
            break;
        }
     }

    if (!file_found) {
        print("File not found.\n");
        return;
    }
    
    // Keep the existing 32KB loading limit.
    if (size > 64) {
        print("Error: File too large for RAM!\n");
        return;
    }
    read_sectors(track, sector, (uint8_t*)load_addr, size);

    // Cast the address to our function pointer type
    program = (ProgramFunc)0x2000;
    
    // Call it!
    program();
}

void cmd_del(char* filename) {
    int i;
    uint8_t track, sector;
    int file_found = 0;

    read_sector(0, 2, directory);
    for (i = 0; i < 512; i += 14) {
        if (directory[i] == 0) break;
        if (compare_name(&directory[i], filename)) {
            track = directory[i + 11];
            sector = directory[i + 12];
            file_found = 1;
            // Mark the directory entry as deleted
            directory[i] = 0xE5;
            write_sector(0, 2, directory);
            print("File deleted.\n");
            return;
        }
    }

    if (!file_found) {
        print("File not found.\n");
    }
}

void cmd_mkdir(char* name) {
    int i, j;
    uint8_t track, sector;
    
    format_filename(formatted_name, name);
    if (compare_name(directory, name)) {
        print("Directory already exists.\n");
        return;
    }
    
    find_free_space(&track, &sector);
    sector++; // Match your data offset convention
    
    // Initialize the empty directory sector
    for (i = 0; i < 512; i++) empty_sector[i] = 0;
    
    // Metadata: Parent pointer
    empty_sector[504] = current_dir_track;
    empty_sector[505] = current_dir_sector;
    
    // Metadata: Own name
    for (i = 0; i < 6; i++) empty_sector[506 + i] = formatted_name[i];
    
    // Write the sector
    write_sector(track, sector, empty_sector);
    
    // Add entry to current directory
    read_sector(current_dir_track, current_dir_sector, directory);
    for (i = 0; i < 504; i += 14) {
        if (directory[i] == 0) {
            for (j = 0; j < 11; j++) directory[i + j] = formatted_name[j];
            directory[i + 11] = track;
            directory[i + 12] = sector;
            directory[i + 13] = 1; // Size = 1 sector
            break;
        }
    }
    write_sector(current_dir_track, current_dir_sector, directory);
    print("Directory created.\n");
}

void cmd_cd(char* name) {
    int i;
    uint8_t track, sector;
    char formatted_name[11];
    
    format_filename(formatted_name, name);
    
    read_sector(current_dir_track, current_dir_sector, directory);
    for (i = 0; i < 504; i += 14) {
        if (directory[i] == 0) break;
        if (directory[i] == 0xE5) continue;
        
        // Check if the name matches AND it's a directory (extension "DIR")
        if (compare_name(&directory[i], name) && 
            directory[i + 8] == 'D' && directory[i + 9] == 'I' && directory[i + 10] == 'R') {
            
            current_dir_track = directory[i + 11];
            current_dir_sector = directory[i + 12];
            print("Directory changed.\n");
            return;
        }
    }
    print("Directory not found.\n");
}

void cmd_cd_parent(void) {
    uint8_t parent_track, parent_sector;
    
    read_sector(current_dir_track, current_dir_sector, dir_sector);
    parent_track = dir_sector[504];
    parent_sector = dir_sector[505];
    
    if (parent_track == current_dir_track && parent_sector == current_dir_sector) {
        print("Already at root.\n");
        return;
    }
    
    current_dir_track = parent_track;
    current_dir_sector = parent_sector;
    print("Moved to parent.\n");
}

void main(void) {
    int i;
    int cmd_end;
    char* args;
    char* cmd_name;
    
    print("WOS v1.0\n");
    
    while (1) {
        print("> ");
        get_line(input_buffer, 64);
        
        if (input_buffer[0] == 0) continue;
        
        to_upper(input_buffer);
        
        // Split command and args
        cmd_end = 0;
        while (input_buffer[cmd_end] != ' ' && input_buffer[cmd_end] != 0) cmd_end++;
        
        if (input_buffer[cmd_end] == ' ') {
            input_buffer[cmd_end] = 0;
            args = &input_buffer[cmd_end + 1];
        } else {
            args = &input_buffer[cmd_end];
        }
        cmd_name = input_buffer;
        
        // Direct comparison
        if (cmd_name[0] == 'C' && cmd_name[1] == 'A' && cmd_name[2] == 'T' && cmd_name[3] == 0) {
            cmd_cat(args);
        } else if (cmd_name[0] == 'D' && cmd_name[1] == 'I' && cmd_name[2] == 'R' && cmd_name[3] == 0) {
            cmd_dir(args);
        } else if (cmd_name[0] == 'E' && cmd_name[1] == 'D' && cmd_name[2] == 'I' && cmd_name[3] == 'T' && cmd_name[4] == 0) {
            cmd_edit(args);
        } else if (cmd_name[0] == 'H' && cmd_name[1] == 'E' && cmd_name[2] == 'L' && cmd_name[3] == 'P' && cmd_name[4] == 0) {
            cmd_help(args);
        } else if (cmd_name[0] == 'R' && cmd_name[1] == 'U' && cmd_name[2] == 'N' && cmd_name[3] == 0) {
            cmd_run(args);
        } else if (cmd_name[0] == 'D' && cmd_name[1] == 'E' && cmd_name[2] == 'L' && cmd_name[3] == 0) {
            cmd_del(args);
        } else if (cmd_name[0] == 'M' && cmd_name[1] == 'K' && cmd_name[2] == 'D' && cmd_name[3] == 'I' && cmd_name[4] == 'R' && cmd_name[5] == 0) {
            cmd_mkdir(args);
        } else if (cmd_name[0] == 'C' && cmd_name[1] == 'D' && cmd_name[2] == 0) {
            cmd_cd(args);
        } else if (cmd_name[0] == 'C' && cmd_name[1] == 'D' && cmd_name[2] == 'P' && cmd_name[3] == 0) {
            cmd_cd_parent();
        } else {
            print("Unknown command.\n");
        }
    }
}