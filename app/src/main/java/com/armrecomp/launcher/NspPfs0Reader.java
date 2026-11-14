package com.armrecomp.launcher;

import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/** Reads the public PFS0 directory structure inside an NSP. It does not decrypt NCA payloads. */
public final class NspPfs0Reader {
    private static final long MAX_ENTRIES = 100_000;
    private NspPfs0Reader() {}

    public static final class Entry {
        public final String name;
        public final long size;
        public Entry(String name, long size) { this.name = name; this.size = size; }
    }

    public static final class Result {
        public final List<Entry> entries;
        public final int ncaCount;
        public final int ticketCount;
        public final long totalPayloadBytes;
        public final String summary;
        Result(List<Entry> entries, int ncaCount, int ticketCount, long totalPayloadBytes) {
            this.entries = Collections.unmodifiableList(entries);
            this.ncaCount = ncaCount;
            this.ticketCount = ticketCount;
            this.totalPayloadBytes = totalPayloadBytes;
            this.summary = "PFS0 directory read successfully · " + entries.size() + " files · " + ncaCount + " NCA · " + ticketCount + " ticket";
        }
    }

    public static Result read(File file) throws IOException {
        try (RandomAccessFile raf = new RandomAccessFile(file, "r")) {
            if (raf.length() < 16) throw new IOException("File is too small to contain a PFS0 header");
            byte[] magic = new byte[4]; raf.readFully(magic);
            if (magic[0] != 'P' || magic[1] != 'F' || magic[2] != 'S' || magic[3] != '0') {
                throw new IOException("PFS0 header not found. This file may use an unsupported container layout.");
            }
            long count = readU32(raf);
            long stringTableSize = readU32(raf);
            readU32(raf); // reserved
            if (count < 1 || count > MAX_ENTRIES) throw new IOException("Invalid PFS0 file-entry count: " + count);
            long entriesBytes = count * 0x18L;
            long stringStart = 16L + entriesBytes;
            long dataStart = stringStart + stringTableSize;
            if (stringStart < 16L || dataStart < stringStart || dataStart > raf.length()) throw new IOException("PFS0 directory exceeds file bounds");
            if (stringTableSize > 32L * 1024L * 1024L) throw new IOException("PFS0 filename table is unexpectedly large");
            byte[] strings = new byte[(int) stringTableSize];
            raf.seek(stringStart); raf.readFully(strings);
            List<Entry> entries = new ArrayList<>((int) count);
            int nca = 0, tickets = 0; long total = 0;
            raf.seek(16L);
            for (int i = 0; i < (int) count; i++) {
                long offset = readU64(raf);
                long size = readU64(raf);
                long nameOffset = readU32(raf);
                readU32(raf); // reserved
                if (nameOffset >= strings.length) throw new IOException("Invalid filename offset in PFS0 entry " + i);
                if (offset > raf.length() - dataStart || size > raf.length() - dataStart - offset) throw new IOException("PFS0 entry points outside the package: " + i);
                int start = (int) nameOffset, end = start;
                while (end < strings.length && strings[end] != 0) end++;
                if (end == strings.length) throw new IOException("Unterminated filename in PFS0 directory");
                String name = new String(strings, start, end - start, StandardCharsets.UTF_8);
                if (name.isEmpty()) throw new IOException("Empty filename in PFS0 directory");
                String lower = name.toLowerCase(java.util.Locale.ROOT);
                if (lower.endsWith(".nca")) nca++;
                if (lower.endsWith(".tik")) tickets++;
                if (Long.MAX_VALUE - total < size) throw new IOException("PFS0 payload size overflow");
                total += size;
                entries.add(new Entry(name, size));
            }
            return new Result(entries, nca, tickets, total);
        }
    }

    private static long readU32(RandomAccessFile raf) throws IOException {
        long b0 = raf.readUnsignedByte(), b1 = raf.readUnsignedByte(), b2 = raf.readUnsignedByte(), b3 = raf.readUnsignedByte();
        return b0 | (b1 << 8) | (b2 << 16) | (b3 << 24);
    }
    private static long readU64(RandomAccessFile raf) throws IOException {
        long lo = readU32(raf), hi = readU32(raf);
        if ((hi & 0x80000000L) != 0) throw new IOException("PFS0 entry uses an unsupported size above 2 GiB range");
        return lo | (hi << 32);
    }
}
