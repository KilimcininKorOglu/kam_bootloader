#!/usr/bin/env python3
"""bin2h.py: write a file as an array of C.
Usage: bin2h.py IN OUT NAME
"""
import sys


def main() -> None:
    with open(sys.argv[1], 'rb') as f:
        data = f.read()
    rows = [', '.join(str(b) for b in data[i:i + 16])
            for i in range(0, len(data), 16)]
    with open(sys.argv[2], 'w', encoding='ascii') as f:
        f.write(f'static const unsigned char {sys.argv[3]}[] = {{\n')
        f.write(',\n'.join(rows) + '};\n')


if __name__ == '__main__':
    main()
