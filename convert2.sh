#!/bin/bash
# Скрипт для конвертации с правильными атрибутами

if [ "$#" -ne 1 ]; then
    echo "Usage: $0 <rom_file>"
    exit 1
fi

ROM_FILE="$1"
ROM_NAME=$(basename "$ROM_FILE" .gb)
ROM_NAME=${ROM_NAME//-/_}
ROM_NAME=${ROM_NAME// /_}

echo "Converting $ROM_FILE to assets/rom.c with Flash attributes"

# Создаем временный файл
xxd -i "$ROM_FILE" > assets/rom.tmp

# Добавляем атрибуты .rodata
sed -i '' "1s/^/const /" assets/rom.tmp
sed -i '' "s/${ROM_NAME}_gb/rom_gb/g" assets/rom.tmp
sed -i '' "s/${ROM_NAME}_gb_len/rom_gb_len/g" assets/rom.tmp
sed -i '' "/rom_gb\[\] = {/ s/] = {/] __attribute__((section\(\".rodata\"\))) = {/" assets/rom.tmp
sed -i '' "/rom_gb_len = / s/;$/ __attribute__((section\(\".rodata\"\)));/" assets/rom.tmp

mv assets/rom.tmp assets/rom.c

echo "Done! ROM will be stored in Flash"