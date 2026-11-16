package dev.armrecomp.launcher

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
import java.util.Locale

/**
 * Walks a user-chosen folder through the Storage Access Framework and recognises files by their PLAIN headers
 * (native probe, see detect.cpp). Nothing here decrypts anything: .nca files are listed by name and never opened.
 */
object GameScan {
    data class FileEntry(val rel: String, val size: Long, val uri: Uri)
    data class Found(val rel: String, val kind: String, val detail: String)

    fun gb(b: Long): String = String.format(Locale.US, "%.1f GB", b / 1073741824.0)

    class Result(val files: List<FileEntry>, val found: List<Found>, val truncated: Boolean, val cancelled: Boolean) {
        val totalBytes: Long get() = files.sumOf { it.size }
        fun of(kind: String): List<Found> = found.filter { it.kind == kind }

        /** Build id from the plain NSO header of "main" (or any NSO). No version table is bundled: this is the raw id. */
        fun buildId(): String? {
            val nso = of("nso")
            val main = nso.firstOrNull { it.rel.substringAfterLast('/').equals("main", true) } ?: nso.firstOrNull()
            return main?.detail?.substringAfter("build id ", "")?.takeIf { it.isNotEmpty() }
        }

        fun summary(): String {
            val sb = StringBuilder()
            sb.appendLine("${files.size} files, ${gb(totalBytes)}" + if (cancelled) "  (scan cancelled)" else if (truncated) "  (list truncated)" else "")
            val nso = of("nso")
            if (nso.isNotEmpty()) {
                sb.appendLine("\nExeFS executables (plain NSO): ${nso.size}")
                nso.take(8).forEach { f -> sb.appendLine("  ${f.rel.substringAfterLast('/')}  build ${f.detail.substringAfter("build id ", "?").take(16)}") }
            }
            of("npdm").firstOrNull()?.let { sb.appendLine("\nProgram metadata: ${it.detail.substringAfter("(NPDM), ")}") }
            val nsp = of("nsp")
            if (nsp.isNotEmpty()) { sb.appendLine("\nNSP containers: ${nsp.size}"); nsp.take(5).forEach { sb.appendLine("  ${it.rel.substringAfterLast('/')}: ${it.detail}") } }
            of("nsp-bad").forEach { sb.appendLine("\n${it.rel.substringAfterLast('/')}: ${it.detail}") }
            val xci = of("xci"); if (xci.isNotEmpty()) sb.appendLine("\nXCI images: ${xci.size} (listed only)")
            val nca = of("nca"); if (nca.isNotEmpty()) sb.appendLine("\nEncrypted NCA files: ${nca.size} (listed only, never opened or decrypted)")
            of("romfs").forEach { sb.appendLine("\nRomFS image: ${it.rel}  (${it.detail})") }
            val rom = files.filter { val p = "/" + it.rel.lowercase(); p.contains("/romfs/") }
            if (rom.isNotEmpty()) sb.appendLine("\nRomFS folder: ${rom.size} files, ${gb(rom.sumOf { it.size })}")
            of("image").firstOrNull()?.let { sb.appendLine("\nrecompiler image: ${it.rel}  (${it.detail})") }
            sb.appendLine()
            sb.append(when {
                nso.isNotEmpty() && (of("romfs").isNotEmpty() || rom.isNotEmpty()) -> "Plain executables and RomFS found: ready."
                nso.isNotEmpty() -> "Plain executables found. No RomFS image or romfs folder seen yet."
                nsp.isNotEmpty() || nca.isNotEmpty() || xci.isNotEmpty() ->
                    "Only containers / encrypted content found. This app does not decrypt them: extract ExeFS and RomFS with your own tools and choose that folder."
                files.isEmpty() -> "The folder is empty or could not be read."
                else -> "No known game files recognised in this folder."
            })
            return sb.toString()
        }
    }

    private val exefsNames = setOf("main", "rtld", "sdk")
    private fun interesting(rel: String): Boolean {
        val n = rel.substringAfterLast('/').lowercase()
        val dir = rel.lowercase().substringBeforeLast('/', "")
        return n.endsWith(".nsp") || n.endsWith(".xci") || n.endsWith(".nso") || n.endsWith(".npdm") || n == "image.bin" ||
            n == "romfs.bin" || n == "romfs" || n.endsWith(".romfs") ||
            n in exefsNames || Regex("subsdk\\d").matches(n) || (dir.contains("exefs") && !n.contains('.'))
    }

    fun scan(ctx: Context, tree: Uri, cancelled: () -> Boolean, progress: (String) -> Unit): Result {
        val cr = ctx.contentResolver
        val files = ArrayList<FileEntry>()
        val queue = ArrayDeque<Triple<String, String, Int>>()   // document id, relative path, depth
        queue.add(Triple(DocumentsContract.getTreeDocumentId(tree), "", 0))
        var truncated = false
        while (queue.isNotEmpty() && !cancelled()) {
            val (docId, rel, depth) = queue.removeFirst()
            val children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, docId)
            val cols = arrayOf(DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                DocumentsContract.Document.COLUMN_MIME_TYPE, DocumentsContract.Document.COLUMN_SIZE)
            cr.query(children, cols, null, null, null)?.use { c ->
                while (c.moveToNext()) {
                    val id = c.getString(0) ?: continue
                    val name = c.getString(1) ?: continue
                    if (name == ".." || name == "." || name.contains('/')) continue
                    val path = if (rel.isEmpty()) name else "$rel/$name"
                    if (c.getString(2) == DocumentsContract.Document.MIME_TYPE_DIR) {
                        if (depth < 8) queue.add(Triple(id, path, depth + 1)) else truncated = true
                    } else if (files.size < 50000) {
                        files.add(FileEntry(path, if (c.isNull(3)) 0L else c.getLong(3), DocumentsContract.buildDocumentUriUsingTree(tree, id)))
                        if (files.size % 200 == 0) progress("Scanning... ${files.size} files")
                    } else truncated = true
                }
            }
        }

        val found = ArrayList<Found>()
        var probes = 0
        for (f in files) {
            if (cancelled()) break
            val name = f.rel.substringAfterLast('/')
            if (name.endsWith(".nca", true)) { found.add(Found(f.rel, "nca", "encrypted content archive (listed only)")); continue }   // never opened
            if (!interesting(f.rel)) continue
            if (probes++ >= 400) { truncated = true; break }
            val fd = try { cr.openFileDescriptor(f.uri, "r")?.detachFd() } catch (e: Exception) { null } ?: continue
            val r = NativeBridge.probeFile(fd, name)
            val tab = r.indexOf('\t')
            if (tab > 0) found.add(Found(f.rel, r.substring(0, tab), r.substring(tab + 1)))
        }
        return Result(files, found, truncated, cancelled())
    }
}
