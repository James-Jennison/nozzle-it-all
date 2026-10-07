package com.nozzleitall.project

import java.io.File
import org.junit.Assume.assumeTrue
import org.junit.Test

/** Stage 0 probe (ForgeMatter prototype): read provider 3MFs from E7_DIR, report paint stats, round-trip through write/read. Skipped when E7_DIR is unset. */
class E7ProbeTest {
    @Test fun probe() {
        val dir = System.getenv("E7_DIR"); assumeTrue(dir != null)
        for (f in File(dir).listFiles { x -> x.name.endsWith(".3mf") }!!.sortedBy { it.name }) {
            val t0 = System.nanoTime()
            val r = runCatching { ThreeMf.read(f) }
            val ms = (System.nanoTime() - t0) / 1_000_000
            val p = r.getOrNull()
            if (p == null) { println("E7 ${f.name}: READ FAILED ${r.exceptionOrNull()}"); continue }
            val tris = p.objects.sumOf { it.mesh.triangles.size / 3 }
            val painted = p.objects.sumOf { o -> o.mesh.paint?.count { it != null } ?: 0 }
            val codes = p.objects.sumOf { o -> o.mesh.paint?.sumOf { it?.length ?: 0 } ?: 0 }
            val states = p.objects.flatMap { o -> o.mesh.paint?.filterNotNull() ?: emptyList() }
                .flatMap { Paint.decode(it).let { n -> leaves(n) } }.toSortedSet()
            println("E7 ${f.name}: ${ms}ms objects=${p.objects.size} tris=$tris painted=$painted codeChars=$codes states=$states filaments=${p.filaments.map { it.colorHex }} ")
            val out = File.createTempFile("e7rt", ".3mf")
            val rt = runCatching { out.writeBytes(ThreeMf.write(p)); ThreeMf.read(out) }
            val q = rt.getOrNull()
            if (q == null) println("E7   roundtrip FAILED ${rt.exceptionOrNull()}")
            else {
                val same = p.objects.size == q.objects.size && p.objects.indices.all { i ->
                    p.objects[i].mesh.paint?.toList() == q.objects[i].mesh.paint?.toList() &&
                        p.objects[i].mesh.triangles.contentEquals(q.objects[i].mesh.triangles) }
                println("E7   roundtrip paint+topology identical=$same size=${out.length()}")
            }
            out.delete()
        }
    }
    private fun leaves(n: Paint.Node): List<Int> = when (n) {
        is Paint.Node.Leaf -> listOf(n.state)
        is Paint.Node.Split -> n.children.flatMap { leaves(it) }
    }
}
