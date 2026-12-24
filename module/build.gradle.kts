import android.databinding.tool.ext.capitalizeUS
import java.security.MessageDigest
import org.apache.tools.ant.filters.ReplaceTokens

import org.apache.tools.ant.filters.FixCrLfFilter

import org.apache.commons.codec.binary.Hex
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.security.KeyFactory
import java.security.KeyPairGenerator
import java.security.Signature
import java.security.interfaces.EdECPrivateKey
import java.security.interfaces.EdECPublicKey
import java.security.spec.EdECPrivateKeySpec
import java.security.spec.NamedParameterSpec
import java.util.TreeSet

plugins {
    alias(libs.plugins.agp.lib)
}

val moduleId: String by rootProject.extra
val moduleName: String by rootProject.extra
val verCode: Int by rootProject.extra
val verName: String by rootProject.extra
val minAPatchVersion: Int by rootProject.extra
val minKsuVersion: Int by rootProject.extra
val minKsudVersion: Int by rootProject.extra
val maxKsuVersion: Int by rootProject.extra
val minMagiskVersion: Int by rootProject.extra
val workDirectory: String by rootProject.extra
val commitHash: String by rootProject.extra

android {
    buildFeatures {
        buildConfig = false
    }
    androidResources.enable = false
}

// AGP 9 removed `android.ndkDirectory`; resolve the NDK lazily through the provider.
val ndkDirProvider = androidComponents.sdkComponents.ndkDirectory

androidComponents.onVariants { variant ->
    val variantLowered = variant.name.lowercase()
    val variantCapped = variant.name.capitalizeUS()
    val buildTypeLowered = variant.buildType?.lowercase()

    // The daemon (C, loader/src/daemon, built by :loader as libzygiskd.so) ships as
    // bin/<abi>/kzd, stripped, with a gnu-debuglink to symbols/<variant>/<abi>/kzd.debug and
    // its build id - what the Rust daemon's build did. The name in the ZIP matters because
    // --add-gnu-debuglink writes it into the shipped binary, where `strings` reads it.
    val daemonDir = layout.buildDirectory.dir("intermediates/zygiskd/$variantLowered")
    val daemonSymbols = layout.buildDirectory.dir("symbols/$variantLowered")
    val loaderLibs = project(":loader").layout.buildDirectory
        .dir("intermediates/merged_native_libs/$variantLowered/merge${variantCapped}NativeLibs/out/lib")
    val stripDaemonTask = task("stripDaemon$variantCapped") {
        group = "module"
        dependsOn(":loader:assemble$variantCapped")
        doLast {
            val prebuilt = File(ndkDirProvider.get().asFile, "toolchains/llvm/prebuilt").listFiles()?.firstOrNull()
                ?: error("NDK LLVM toolchain not found")
            val exeExt = if (prebuilt.name.contains("windows")) ".exe" else ""
            val objcopy = File(prebuilt, "bin/llvm-objcopy$exeExt").absolutePath
            val strip = File(prebuilt, "bin/llvm-strip$exeExt").absolutePath
            val abis = loaderLibs.get().asFile.listFiles()?.filter { File(it, "libzygiskd.so").isFile }.orEmpty()
            check(abis.isNotEmpty()) { "libzygiskd.so was not built" }
            abis.forEach { abiDir ->
                val out = daemonDir.get().dir(abiDir.name).asFile.apply { mkdirs() }
                File(abiDir, "libzygiskd.so").copyTo(File(out, "kzd"), overwrite = true)
                val symbol = daemonSymbols.get().file("${abiDir.name}/kzd.debug").asFile
                symbol.parentFile.mkdirs()
                fun run(vararg args: String) =
                    providers.exec { workingDir = out; commandLine(*args) }.result.get().assertNormalExitValue()
                run(objcopy, "--only-keep-debug", "kzd", symbol.absolutePath)
                run(strip, "--strip-all", "-R", ".comment", "-R", ".riscv.attributes", "-R", ".ARM.attributes", "kzd")
                run(objcopy, "--add-gnu-debuglink=${symbol.absolutePath}", "kzd")
            }
        }
    }

    val moduleDir = layout.buildDirectory.dir("outputs/module/$variantLowered")
    val zipFileName = "$moduleName-$verName-$verCode-$commitHash-$buildTypeLowered.zip".replace(' ', '-')

    val prepareModuleFilesTask = task<Sync>("prepareModuleFiles$variantCapped") {
        group = "module"
        dependsOn(
            ":loader:assemble$variantCapped",
            stripDaemonTask,
        )
        into(moduleDir)
        from("$projectDir/src") {
            exclude("module.prop", "customize.sh", "spoof-props.sh", "safe-resetprop.sh", "uninstall.sh", "diagnostics.sh", "bootlib.sh", "webroot/icon.svg", "webroot/kernelsu.js")
            // Images are copied as they are (below): the line-ending filter reads a file as text
            // and turned every non-UTF-8 byte of webroot/icon.png into U+FFFD, so no app could
            // decode the module-list icon.
            exclude("**/*.png", "**/*.jpg", "**/*.webp")
            // The automatic detector log collector is a debug tool: a release ZIP has neither it
            // nor the lines that call it (the ones that end in "# @debug").
            if (buildTypeLowered != "debug") {
                exclude("autodiag.sh")
                filter { line: String -> if (line.trimEnd().endsWith("# @debug")) null else line }
            }
            filter<FixCrLfFilter>("eol" to FixCrLfFilter.CrLf.newInstance("lf"))
        }
        from("$projectDir/src") {
            include("**/*.png", "**/*.jpg", "**/*.webp")
        }
        from("$projectDir/src") {
            include("module.prop")
            expand(
                "moduleId" to moduleId,
                "moduleName" to moduleName,
                // Short on purpose: managers and the WebUI show this line. Debug builds say so.
                "versionName" to if (buildTypeLowered == "debug") "$verName-debug" else verName,
                "versionCode" to verCode,
            )
        }
        from("$projectDir/src") {
            include("customize.sh", "safe-resetprop.sh", "spoof-props.sh", "uninstall.sh", "diagnostics.sh", "bootlib.sh")
            val tokens = mapOf(
                "DEBUG" to if (buildTypeLowered == "debug") "true" else "false",
                "MIN_APATCH_VERSION" to "$minAPatchVersion",
                "MIN_KSU_VERSION" to "$minKsuVersion",
                "MIN_KSUD_VERSION" to "$minKsudVersion",
                "MAX_KSU_VERSION" to "$maxKsuVersion",
                "MIN_MAGISK_VERSION" to "$minMagiskVersion",
                "WORK_DIRECTORY" to "$workDirectory",
            )
            filter<ReplaceTokens>("tokens" to tokens)
            if (buildTypeLowered != "debug") {
                filter { line: String -> if (line.trimEnd().endsWith("# @debug")) null else line }
            }
            filter<FixCrLfFilter>("eol" to FixCrLfFilter.CrLf.newInstance("lf"))
        }
        into("bin") {
            from(daemonDir)
            include("**/kzd")
        }
        into("lib") {
            from(project(":loader").layout.buildDirectory.dir("intermediates/stripped_native_libs/$variantLowered/strip${variantCapped}DebugSymbols/out/lib"))
            include("**/libzygisk.so", "**/libzygisk_ptrace.so", "**/libsys_bridge.so")
        }

        doLast {
            // ksud before v1.0.1 parses sepolicy.rule strictly with no notion of
            // comments: a '#' line reaches PolicyStatement::parse, fails, and aborts
            // the install. No ksud ever reads them either way, since live_patch()
            // parses non-strict, so the rationale stays in the source file and never
            // ships. This runs before the hashes below are written.
            val rule = moduleDir.get().file("sepolicy.rule").asFile
            rule.writeText(
                rule.readLines()
                    .filterNot { it.isBlank() || it.trimStart().startsWith("#") }
                    .joinToString(separator = "\n", postfix = "\n")
            )

            // One page script: the KernelSU bridge (kernelsu.js) goes in front of script.js and the
            // separate file and its <script> tag are dropped. Both were classic scripts sharing one
            // global scope, so the result is the same; one file less on the device.
            val webroot = moduleDir.get().dir("webroot").asFile
            val pageScript = File(webroot, "script.js")
            pageScript.writeText(File(projectDir, "src/webroot/kernelsu.js").readText().trimEnd() + "\n" + pageScript.readText())
            val page = File(webroot, "index.html")
            page.writeText(page.readText().replace("  <script src=\"kernelsu.js\"></script>\n", ""))
            check(!page.readText().contains("kernelsu.js")) { "index.html still loads kernelsu.js" }

            if (buildTypeLowered == "release") {
                // The Russian texts ship like the other languages (webroot/locales): without their
                // keys, in the order of the English ones; one line puts the keys back. The source
                // stays readable. About 2.5 KB on the device.
                fun russianWithoutKeys(js: String): String {
                    val line = Regex("^ {4}(\\w+): (\"(?:[^\"\\\\]|\\\\.)*\"),?$")
                    fun block(lang: String): MatchResult = Regex("(?m)^ {2}$lang: \\{\n([\\s\\S]*?)\n {2}\\}").find(js) ?: error("script.js: no texts for $lang")
                    fun texts(b: MatchResult) = b.groupValues[1].lines().filterNot { it.isBlank() || it.trimStart().startsWith("//") }
                        .map { l -> (line.find(l) ?: error("script.js: one text per line expected: $l")).let { it.groupValues[1] to it.groupValues[2] } }
                    val ru = block("ru"); val en = texts(block("en")).map { it.first }; val dict = texts(ru).toMap()
                    check(en.toSet() == dict.keys && en.size == en.toSet().size) { "script.js: ru and en differ in keys" }
                    val end = js.indexOf("\n};\n", js.indexOf("const I18N = {")) + 4
                    return js.substring(0, ru.range.first) + "  ru: [" + en.joinToString(",") { dict.getValue(it) } + "]" +
                        js.substring(ru.range.last + 1, end) +
                        "I18N.ru = Object.fromEntries(Object.keys(I18N.en).map((k, i) => [k, I18N.ru[i]]));\n" + js.substring(end)
                }
                pageScript.writeText(russianWithoutKeys(pageScript.readText()))
                // JavaScript and CSS go through esbuild (pinned; UTF-8
                // text stays as is). Without node/npx the line-based squeeze below is used instead:
                // larger, same behaviour.
                // script.js is wrapped in one function scope (--format=iife) so its top-level names
                // are shortened too: the page has no inline handlers and no other script reads them
                // (the head script is self-contained; kernelsu.js is dropped from release).
                fun esbuild(f: File, iife: Boolean = false): Boolean = try {
                    val out = File(f.path + ".min")
                    val r = providers.exec {
                        commandLine(listOf("npx", "--yes", "esbuild@0.25.0", f.path, "--minify", "--charset=utf8",
                            "--log-level=warning", "--outfile=${out.path}") + (if (iife) listOf("--format=iife") else emptyList()))
                        isIgnoreExitValue = true
                    }.result.get().exitValue
                    if (r == 0 && out.length() > 0) { out.copyTo(f, overwrite = true); out.delete(); true }
                    else { out.delete(); false }
                } catch (e: Exception) { false }
                fun squeeze(text: String, dropSlashComments: Boolean) = text.lines()
                    .map { it.trim() }
                    .filterNot { it.isEmpty() || (dropSlashComments && it.startsWith("//")) }
                    .joinToString(separator = "\n", postfix = "\n")
                // index.html after the line squeeze: a tag-aware pass that changes only markup,
                // never what the parser builds or the page renders.
                // - Attribute values lose their quotes where HTML allows an unquoted value
                //   (non-empty, none of whitespace " ' = < > `); a `/>` right after one gets
                //   a space so the slash stays the self-closing mark.
                // - A whitespace-only text node goes when it lies between two block-level tags
                //   (or inside an <svg>), where it renders nothing; elsewhere (around span,
                //   button, label, input, text) it stays as it is.
                // - Text, comments, <!doctype> and the contents of script/style/pre/textarea are
                //   copied unchanged.
                fun minifyHtml(src: String): String {
                    val raw = setOf("script", "style", "pre", "textarea")
                    val block = setOf("html", "head", "body", "main", "header", "footer", "nav", "section", "article",
                        "aside", "div", "p", "h1", "h2", "h3", "h4", "h5", "h6", "ul", "ol", "li", "details", "summary",
                        "title", "meta", "link", "script", "style", "form", "fieldset", "table", "thead", "tbody", "tr")
                    val svgInner = setOf("path", "rect", "circle", "ellipse", "line", "polyline", "polygon", "g",
                        "defs", "lineargradient", "radialgradient", "stop")
                    val unsafe = " \t\n\r\u000c\"'=<>`"
                    // Tokens: a tag (name, closing) or text; text = null name.
                    data class Tok(val text: String, val name: String? = null, val closing: Boolean = false)
                    val toks = ArrayList<Tok>()
                    var i = 0
                    val n = src.length
                    while (i < n) {
                        val c = src[i]
                        val next = if (i + 1 < n) src[i + 1] else ' '
                        if (c == '<' && next == '!') {
                            val end = if (src.startsWith("<!--", i)) src.indexOf("-->", i).let { if (it < 0) n else it + 3 }
                                      else src.indexOf('>', i).let { if (it < 0) n else it + 1 }
                            toks.add(Tok(src.substring(i, end), "!"))
                            i = end
                        } else if (c == '<' && (next.isLetter() || (next == '/' && i + 2 < n && src[i + 2].isLetter()))) {
                            val closing = next == '/'
                            var j = i + (if (closing) 2 else 1)
                            val ns = j
                            while (j < n && !src[j].isWhitespace() && src[j] != '>' && src[j] != '/') j++
                            val name = src.substring(ns, j)
                            val out = StringBuilder("<").append(if (closing) "/" else "").append(name)
                            var lastUnquoted = false
                            var selfClosing = false
                            while (true) {
                                while (j < n && src[j].isWhitespace()) j++
                                check(j < n) { "index.html: unterminated <$name" }
                                if (src[j] == '>') { j++; break }
                                if (src[j] == '/' && j + 1 < n && src[j + 1] == '>') { selfClosing = true; j += 2; break }
                                val as0 = j
                                while (j < n && !src[j].isWhitespace() && src[j] != '=' && src[j] != '>' &&
                                       !(src[j] == '/' && j + 1 < n && src[j + 1] == '>')) j++
                                check(j > as0) { "index.html: bad attribute in <$name" }
                                out.append(' ').append(src, as0, j)
                                var k = j
                                while (k < n && src[k].isWhitespace()) k++
                                lastUnquoted = false
                                if (k < n && src[k] == '=') {
                                    k++
                                    while (k < n && src[k].isWhitespace()) k++
                                    check(k < n) { "index.html: unterminated <$name" }
                                    val q = src[k]
                                    val value: String
                                    if (q == '"' || q == '\'') {
                                        val e = src.indexOf(q, k + 1)
                                        check(e > 0) { "index.html: unterminated attribute value in <$name" }
                                        value = src.substring(k + 1, e)
                                        j = e + 1
                                        if (value.isNotEmpty() && value.none { it in unsafe }) {
                                            out.append('=').append(value); lastUnquoted = true
                                        } else out.append('=').append(q).append(value).append(q)
                                    } else {
                                        val vs = k
                                        while (k < n && !src[k].isWhitespace() && src[k] != '>') k++
                                        value = src.substring(vs, k)
                                        j = k
                                        out.append('=').append(value); lastUnquoted = true
                                    }
                                }
                            }
                            if (selfClosing) out.append(if (lastUnquoted) " />" else "/>") else out.append('>')
                            toks.add(Tok(out.toString(), name.lowercase(), closing))
                            i = j
                            val lname = name.lowercase()
                            if (!closing && !selfClosing && lname in raw) {
                                val e = src.indexOf("</$lname", i, ignoreCase = true)
                                check(e >= 0) { "index.html: unterminated <$lname>" }
                                if (e > i) toks.add(Tok(src.substring(i, e), "#raw"))
                                i = e
                            }
                        } else {
                            var j = src.indexOf('<', i + 1)
                            while (j in 0 until n - 1 && !(src[j + 1].isLetter() || src[j + 1] == '/' || src[j + 1] == '!'))
                                j = src.indexOf('<', j + 1)
                            if (j < 0) j = n
                            toks.add(Tok(src.substring(i, j)))
                            i = j
                        }
                    }
                    fun isTag(t: Tok?) = t?.name != null && t.name != "#raw"
                    fun leftQuiet(t: Tok?) = isTag(t) && (t!!.name == "!" || t.name in block || t.name in svgInner ||
                        (t.name == "svg" && !t.closing))
                    fun rightQuiet(t: Tok?) = isTag(t) && (t!!.name in block || t.name in svgInner ||
                        (t.name == "svg" && t.closing))
                    val sb = StringBuilder()
                    toks.forEachIndexed { idx, t ->
                        val drop = t.name == null && t.text.isBlank() &&
                            leftQuiet(toks.getOrNull(idx - 1)) && rightQuiet(toks.getOrNull(idx + 1))
                        if (!drop) sb.append(t.text)
                    }
                    val result = sb.toString()
                    // Same tags in the same order (names only), or the original stays.
                    fun tags(s: String) = Regex("<(/?[A-Za-z][A-Za-z0-9-]*)").findAll(s).map { it.groupValues[1].lowercase() }.toList()
                    check(tags(result) == tags(src)) { "index.html: the tag sequence changed while minifying" }
                    return result
                }
                // esbuild keeps custom property values exactly as written (it does not interpret
                // them): "--bg: #FFFFFF" and "rgba(12, 18, 15, .52)" keep their spaces and long
                // hex. The space after the colon and after each comma is insignificant CSS
                // whitespace, and #aabbcc is #abc; a value with a quote (a font list) is left
                // alone. About 190 bytes on the device.
                fun tightenCustomProps(css: String): String =
                    Regex("(--[\\w-]+):\\s*([^;{}\"']*)(?=[;}])").replace(css) { m ->
                        m.groupValues[1] + ":" + m.groupValues[2].replace(Regex(",\\s+"), ",")
                            .replace(Regex("#([0-9a-fA-F])\\1([0-9a-fA-F])\\2([0-9a-fA-F])\\3(?![0-9a-fA-F])"), "#$1$2$3").trimEnd()
                    }
                // The fallback ships a larger page; on GitHub Actions it is flagged in the run summary.
                fun noEsbuild(f: File) = logger.warn((if (System.getenv("GITHUB_ACTIONS") == "true") "::warning::" else "") +
                    "esbuild unavailable: ${f.name} squeezed line by line")
                webroot.listFiles()?.forEach { f ->
                    when (f.extension) {
                        "js" -> if (!esbuild(f, iife = f.name == "script.js")) { noEsbuild(f); f.writeText(squeeze(f.readText(), true)) }
                        "css" -> if (!esbuild(f)) { noEsbuild(f); f.writeText(squeeze(f.readText().replace(Regex("/\\*[\\s\\S]*?\\*/"), ""), false)) }
                            else f.writeText(tightenCustomProps(f.readText()))
                        "html" -> {
                            // The inline <script> in the page head (theme before first paint) goes
                            // through esbuild as well; it is two IIFEs, so no top-level name is
                            // involved. Unchanged when esbuild is unavailable.
                            val page = Regex("<script>([\\s\\S]*?)</script>").replace(f.readText().replace(Regex("<!--[\\s\\S]*?-->"), "")) { m ->
                                val js = File(f.path + ".inline.js")
                                js.writeText(m.groupValues[1])
                                val body = if (esbuild(js)) js.readText().trim() else m.groupValues[1]
                                js.delete()
                                "<script>$body</script>"
                            }
                            f.writeText(minifyHtml(squeeze(page, true)))
                        }
                    }
                }

                // Installed shell scripts ship without whole-line comments and blank lines (the
                // shebang stays; no script has a here-document). customize.sh and verify.sh run
                // only at install time and keep theirs.
                //
                // Leading indentation goes too, except on lines that begin inside a quoted string
                // (an awk program, a multi-line message): the quote state is tracked across lines.
                // That result is kept only if bash parses it to the same program as the
                // indented one: `declare -f` prints a function from its parse tree, string
                // contents included, so any change to what the shell sees shows up there.
                // Without bash, or on any difference, the indentation stays.
                fun unindent(text: String): String {
                    var sq = false
                    var dq = false
                    return text.split('\n').joinToString("\n") { raw ->
                        val line = if (sq || dq) raw else raw.trimStart(' ', '\t')
                        var i = 0
                        while (i < line.length) {
                            val c = line[i]
                            when {
                                sq -> if (c == '\'') sq = false
                                c == '\\' -> i++
                                dq -> if (c == '"') dq = false
                                c == '\'' -> sq = true
                                c == '"' -> dq = true
                                c == '#' && (i == 0 || line[i - 1] in " \t;") -> i = line.length
                            }
                            i++
                        }
                        line
                    }
                }
                fun parsed(f: File): String? = try {
                    providers.exec {
                        commandLine("bash", "-c", "eval \"__kz() {\n\$(cat \"\$1\")\n}\" && declare -f __kz", "kz", f.path)
                        isIgnoreExitValue = true
                    }.standardOutput.asText.get().takeIf { it.isNotBlank() }
                } catch (e: Exception) { null }
                moduleDir.get().asFile.listFiles()?.filter { it.extension == "sh" && it.name !in setOf("customize.sh", "verify.sh") }?.forEach { f ->
                    val lines = f.readLines()
                    check(lines.none { Regex("<<-?\\s*['\"]?[A-Za-z_]+").containsMatchIn(it.substringBefore('#')) }) { "${f.name}: here-document" }
                    f.writeText(lines.filterIndexed { i, l -> (i == 0 && l.startsWith("#!")) || !(l.isBlank() || l.trimStart().startsWith("#")) }
                        .joinToString(separator = "\n", postfix = "\n"))
                    val tight = File(f.path + ".unindent")
                    tight.writeText(unindent(f.readText()))
                    val want = parsed(f)
                    if (want != null && want == parsed(tight)) tight.copyTo(f, overwrite = true)
                    else logger.warn("${f.name}: indentation kept (bash unavailable or the parse differs)")
                    tight.delete()
                }
                // customize.sh and verify.sh are not installed but are in the ZIP: their whole-line
                // comments and blank lines go too (the source keeps them), only if bash parses the
                // result to the same program (a '#' line inside a quoted string would differ).
                // Indentation stays: the installer is what a user reads in the ZIP.
                listOf("customize.sh", "verify.sh").map { File(moduleDir.get().asFile, it) }.filter { it.exists() }.forEach { f ->
                    val bare = File(f.path + ".bare")
                    bare.writeText(f.readLines().filterIndexed { i, l -> (i == 0 && l.startsWith("#!")) || !(l.isBlank() || l.trimStart().startsWith("#")) }
                        .joinToString(separator = "\n", postfix = "\n"))
                    val want = parsed(f)
                    if (want != null && want == parsed(bare)) bare.copyTo(f, overwrite = true)
                    else logger.warn("${f.name}: comments kept (bash unavailable or the parse differs)")
                    bare.delete()
                }
            }

            fileTree(moduleDir).visit {
                if (isDirectory) return@visit
                val md = MessageDigest.getInstance("SHA-256")
                file.forEachBlock(4096) { bytes, size ->
                    md.update(bytes, 0, size)
                }
                file(file.path + ".sha256").writeText(Hex.encodeHexString(md.digest()))
            }
        }
    }

    val zipTask = task<Zip>("zip$variantCapped") {
        group = "module"
        dependsOn(prepareModuleFilesTask)
        archiveFileName.set(zipFileName)
        destinationDirectory.set(layout.buildDirectory.dir("outputs/release").get().asFile)
        from(moduleDir)
        // A SHA-256 sidecar next to every module ZIP (KriZygisk).
        doLast {
            val zip = archiveFile.get().asFile
            val md = MessageDigest.getInstance("SHA-256")
            zip.forEachBlock(4096) { bytes, size -> md.update(bytes, 0, size) }
            File(zip.path + ".sha256").writeText(Hex.encodeHexString(md.digest()) + "  " + zip.name + "\n")
        }
    }

    val pushTask = task<Exec>("push$variantCapped") {
        group = "module"
        dependsOn(zipTask)
        commandLine("adb", "push", zipTask.outputs.files.singleFile.path, "/data/local/tmp")
    }

    val installAPatchTask = task("installAPatch$variantCapped") {
        group = "module"
        dependsOn(pushTask)
        doLast {
            providers.exec {
                commandLine(
                    "adb", "shell", "echo",
                    "/data/adb/apd module install /data/local/tmp/$zipFileName",
                    "> /data/local/tmp/install.sh"
                )
            }.result.get()
            providers.exec { commandLine("adb", "shell", "chmod", "755", "/data/local/tmp/install.sh") }.result.get()
            providers.exec { commandLine("adb", "shell", "su", "-c", "/data/local/tmp/install.sh") }.result.get()
        }
    }

    val installKsuTask = task("installKsu$variantCapped") {
        group = "module"
        dependsOn(pushTask)
        doLast {
            providers.exec {
                commandLine(
                    "adb", "shell", "echo",
                    "/data/adb/ksud module install /data/local/tmp/$zipFileName",
                    "> /data/local/tmp/install.sh"
                )
            }.result.get()
            providers.exec { commandLine("adb", "shell", "chmod", "755", "/data/local/tmp/install.sh") }.result.get()
            providers.exec { commandLine("adb", "shell", "su", "-c", "/data/local/tmp/install.sh") }.result.get()
        }
    }

    val installMagiskTask = task<Exec>("installMagisk$variantCapped") {
        group = "module"
        dependsOn(pushTask)
        commandLine("adb", "shell", "su", "-M", "-c", "magisk --install-module /data/local/tmp/$zipFileName")
    }

    task<Exec>("installAPatchAndReboot$variantCapped") {
        group = "module"
        dependsOn(installAPatchTask)
        commandLine("adb", "reboot")
    }

    task<Exec>("installKsuAndReboot$variantCapped") {
        group = "module"
        dependsOn(installKsuTask)
        commandLine("adb", "reboot")
    }

    task<Exec>("installMagiskAndReboot$variantCapped") {
        group = "module"
        dependsOn(installMagiskTask)
        commandLine("adb", "reboot")
    }
}
