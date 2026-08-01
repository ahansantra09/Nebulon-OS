set -e

# Compile the NKRN runtime library with proper flags
gcc \
    -std=c17 \
    -Wall -Wextra -g \
    -fpic \
    -fshort-wchar \
    -mno-red-zone \
    -fno-stack-protector -fno-stack-check \
    -Iinclude \
    -c src/nkrn_open.c -o src/nkrn_open.o

gcc \
    -std=c17 \
    -Wall -Wextra -g \
    -fpic \
    -fshort-wchar \
    -mno-red-zone \
    -fno-stack-protector -fno-stack-check \
    -Iinclude \
    -c src/nkrn_close.c -o src/nkrn_close.o

gcc \
    -std=c17 \
    -Wall -Wextra -g \
    -fpic \
    -fshort-wchar \
    -mno-red-zone \
    -fno-stack-protector -fno-stack-check \
    -Iinclude \
    -c src/nkrn_parse.c -o src/nkrn_parse.o

gcc \
    -std=c17 \
    -Wall -Wextra -g \
    -fpic \
    -fshort-wchar \
    -mno-red-zone \
    -fno-stack-protector -fno-stack-check \
    -Iinclude \
    -c src/nkrn_validate.c -o src/nkrn_validate.o

gcc \
    -std=c17 \
    -Wall -Wextra -g \
    -fpic \
    -fshort-wchar \
    -mno-red-zone \
    -fno-stack-protector -fno-stack-check \
    -Iinclude \
    -c src/nkrn_relocate.c -o src/nkrn_relocate.o

gcc \
    -std=c17 \
    -Wall -Wextra -g \
    -fpic \
    -fshort-wchar \
    -mno-red-zone \
    -fno-stack-protector -fno-stack-check \
    -Iinclude \
    -c src/nkrn_load.c -o src/nkrn_load.o

gcc \
    -std=c17 \
    -Wall -Wextra -g \
    -fpic \
    -fshort-wchar \
    -mno-red-zone \
    -fno-stack-protector -fno-stack-check \
    -Iinclude \
    -c src/nkrn_execute.c -o src/nkrn_execute.o

gcc \
    -std=c17 \
    -Wall -Wextra -g \
    -fpic \
    -fshort-wchar \
    -mno-red-zone \
    -fno-stack-protector -fno-stack-check \
    -Iinclude \
    -c src/nkrn_checksum.c -o src/nkrn_checksum.o

gcc \
    -std=c17 \
    -Wall -Wextra -g \
    -fpic \
    -fshort-wchar \
    -mno-red-zone \
    -fno-stack-protector -fno-stack-check \
    -Iinclude \
    -c src/nkrn_signature.c -o src/nkrn_signature.o

ar rcs build/lib/libnkrn.a src/*.o

# Build mknkrn host tool
gcc \
    -std=c17 \
    -Wall -Wextra -g \
    -Iinclude \
    -Itools/mknkrn \
    -c tools/mknkrn/mknkrn.c -o tools/mknkrn/mknkrn.o

gcc \
    -std=c17 \
    -Wall -Wextra -g \
    -Iinclude \
    -Itools/mknkrn \
    -c tools/mknkrn/cli.c -o tools/mknkrn/cli.o

gcc \
    -std=c17 \
    -Wall -Wextra -g \
    -Iinclude \
    -Itools/mknkrn \
    -c tools/mknkrn/elf.c -o tools/mknkrn/elf.o

gcc \
    -std=c17 \
    -Wall -Wextra -g \
    -Iinclude \
    -Itools/mknkrn \
    -c tools/mknkrn/layout.c -o tools/mknkrn/layout.o

gcc \
    -std=c17 \
    -Wall -Wextra -g \
    -Iinclude \
    -Itools/mknkrn \
    -c tools/mknkrn/writer.c -o tools/mknkrn/writer.o

gcc tools/mknkrn/*.o -o build/bin/mknkrn

echo "NKRN module built successfully."
