package dev.armrecomp.launcher

import java.io.InputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.charset.Charset

/** Reads only the NSP/PFS0 directory. Does not decrypt or extract NCA payloads. */
object Pfs0Inspector {
    private const val MAX_ENTRIES = 100_000
    private const val MAX_STRINGS = 64 * 1024 * 1024

    fun inspect(input: InputStream): String {
        val header = readExact(input, 16) ?: return "File is too small for a PFS0 header."
        val h = ByteBuffer.wrap(header).order(ByteOrder.LITTLE_ENDIAN)
        val magic = ByteArray(4).also { h.get(it) }
        if (String(magic, Charsets.US_ASCII) != "PFS0")
            return "PFS0 signature not found. Not recognized as a standard NSP/PFS0 directory."
        val count = h.int
        val stringSize = h.int
        h.int
        if (count !in 0..MAX_ENTRIES) return "Invalid entry count: $count"
        if (stringSize !in 0..MAX_STRINGS) return "Invalid string table size: $stringSize"
        val tableSize = count.toLong() * 0x18L
        if (tableSize > Int.MAX_VALUE) return "Directory table too large."
        val table = readExact(input, tableSize.toInt()) ?: return "Truncated PFS0 directory table."
        val strings = readExact(input, stringSize) ?: return "Truncated PFS0 string table."
        val entries = ByteBuffer.wrap(table).order(ByteOrder.LITTLE_ENDIAN)
        val out = StringBuilder("PFS0 directory detected\nEntry count: $count\n\n")
        var declaredTotal = 0L
        repeat(count) { i ->
            val offset = entries.long
            val size = entries.long
            val nameOffset = entries.int
            entries.int
            if (offset < 0 || size < 0 || nameOffset < 0 || nameOffset >= strings.size) {
                out.append("${i + 1}. Invalid directory entry\n"); return@repeat
            }
            var end = nameOffset
            while (end < strings.size && strings[end] != 0.toByte()) end++
            if (end == strings.size) { out.append("${i + 1}. Invalid filename\n"); return@repeat }
            val name = String(strings, nameOffset, end - nameOffset, Charset.forName("UTF-8"))
            declaredTotal = if (Long.MAX_VALUE - declaredTotal < size) Long.MAX_VALUE else declaredTotal + size
            out.append("${i + 1}. $name — ${format(size)}")
            if (name.endsWith(".nca", true)) out.append(" [NCA payload; not decrypted]")
            out.append("\n")
        }
        out.append("\nTotal declared payload size: ${format(declaredTotal)}")
        out.append("\nThis is directory metadata only; no protected-content decryption or extraction occurs.")
        return out.toString()
    }

    private fun readExact(input: InputStream, size: Int): ByteArray? {
        val result = ByteArray(size)
        var pos = 0
        while (pos < size) {
            val n = input.read(result, pos, size - pos)
            if (n <= 0) return null
            pos += n
        }
        return result
    }

    private fun format(n: Long): String = when {
        n >= (1L shl 30) -> "%.2f GiB".format(n.toDouble() / (1L shl 30))
        n >= (1L shl 20) -> "%.2f MiB".format(n.toDouble() / (1L shl 20))
        n >= (1L shl 10) -> "%.1f KiB".format(n.toDouble() / (1L shl 10))
        else -> "$n B"
    }
}
