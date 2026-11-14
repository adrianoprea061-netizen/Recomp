package dev.armrecomp.launcher

import java.io.InputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.charset.Charset

/** Read-only PFS0 directory parser. Does not decrypt or extract NCA payloads. */
object Pfs0Inspector {
    private const val MAX_ENTRIES = 100_000
    private const val MAX_STRINGS = 64 * 1024 * 1024

    fun inspect(input: InputStream): String {
        val header = input.readNBytes(16)
        if (header.size != 16) return "File is too small for a PFS0 header."
        val h = ByteBuffer.wrap(header).order(ByteOrder.LITTLE_ENDIAN)
        val magic = ByteArray(4).also { h.get(it) }
        if (String(magic, Charsets.US_ASCII) != "PFS0")
            return "PFS0 signature not found. This may not be a standard NSP/PFS0 container."
        val count = h.int
        val stringSize = h.int
        h.int
        if (count !in 0..MAX_ENTRIES) return "Invalid PFS0 entry count: $count"
        if (stringSize !in 0..MAX_STRINGS) return "Invalid string-table size: $stringSize"
        val tableSize = count.toLong() * 0x18L
        if (tableSize > Int.MAX_VALUE) return "Directory table too large."
        val table = input.readNBytes(tableSize.toInt())
        if (table.size != tableSize.toInt()) return "Truncated PFS0 directory table."
        val strings = input.readNBytes(stringSize)
        if (strings.size != stringSize) return "Truncated PFS0 string table."
        val entries = ByteBuffer.wrap(table).order(ByteOrder.LITTLE_ENDIAN)
        val dataStart = 16L + tableSize + stringSize
        val out = StringBuilder("PFS0 container detected\nEntries: $count\nData section starts at: $dataStart bytes\n\n")
        var total = 0L
        repeat(count) { idx ->
            val offset = entries.long
            val size = entries.long
            val nameOffset = entries.int
            entries.int
            if (offset < 0 || size < 0 || nameOffset < 0 || nameOffset >= strings.size) {
                out.append("${idx + 1}. Invalid directory entry\n"); return@repeat
            }
            var end = nameOffset
            while (end < strings.size && strings[end] != 0.toByte()) end++
            if (end == strings.size) { out.append("${idx + 1}. Invalid filename\n"); return@repeat }
            val name = String(strings, nameOffset, end - nameOffset, Charset.forName("UTF-8"))
            total += size
            out.append("${idx + 1}. $name — ${format(size)}")
            if (name.endsWith(".nca", true)) out.append(" [NCA payload; not decrypted]")
            out.append("\n")
        }
        out.append("\nTotal declared payload size: ${format(total)}")
        out.append("\nDirectory inspection only; no NCA decryption or protected-content extraction is performed.")
        return out.toString()
    }

    private fun format(n: Long): String = when {
        n >= 1L shl 30 -> "%.2f GiB".format(n.toDouble() / (1L shl 30))
        n >= 1L shl 20 -> "%.2f MiB".format(n.toDouble() / (1L shl 20))
        n >= 1L shl 10 -> "%.1f KiB".format(n.toDouble() / (1L shl 10))
        else -> "$n B"
    }
}
