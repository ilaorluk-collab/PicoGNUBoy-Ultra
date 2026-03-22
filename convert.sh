#!/bin/bash
# Скрипт для конвертации Game Boy ROM в C-массив

if [ "$#" -ne 1 ]; then
    echo "Usage: $0 <rom_file>"
    exit 1
fi

ROM_FILE="$1"
ROM_NAME=$(basename "$ROM_FILE" .gb)
ROM_NAME=${ROM_NAME//-/_}
ROM_NAME=${ROM_NAME// /_}

echo "Converting $ROM_FILE to assets/rom.c"

# Конвертируем
xxd -i "$ROM_FILE" > assets/rom.c

# Заменяем имена переменных
sed -i '' "s/${ROM_NAME}_gb/rom_gb/g" assets/rom.c
sed -i '' "s/${ROM_NAME}_gb_len/rom_gb_len/g" assets/rom.c

echo "Done! Variables renamed to rom_gb/rom_gb_len"