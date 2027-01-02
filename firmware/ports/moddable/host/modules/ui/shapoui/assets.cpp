// Reuse exactly the ESP-IDF host bitmaps without generating C arrays.
#define EMBED(name) asm(".section .rodata." #name ",\"a\"\n.balign 4\n" \
    ".global _binary_" #name "_bin_start\n_binary_" #name "_bin_start:\n" \
    ".incbin \"" #name ".bin\"\n.previous\n")
EMBED(sprites);
EMBED(face_masks);
EMBED(drawer_font);
EMBED(settings_font);
EMBED(task_indicator);
EMBED(balloon);
