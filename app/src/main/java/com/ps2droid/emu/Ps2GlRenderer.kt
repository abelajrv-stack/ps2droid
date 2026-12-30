package com.ps2droid.emu

import android.opengl.GLES30
import android.opengl.GLSurfaceView
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.FloatBuffer
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10

enum class VideoFilterMode(val code: Int, val label: String) {
    BILINEAR(0, "Bilineal GPU"),
    SHARP_NEAREST(1, "Píxel Nítido"),
    PS2_CRT(2, "CRT PS2 448i")
}

// Hardware-accelerated OpenGL ES 3.0 presentation renderer.
// Offloads scaling, color presentation, and optional CRT scanlines to Mali / Adreno / Xclipse / PowerVR GPUs.
class Ps2GlRenderer(
    private val onGpuDetected: (vendor: String, renderer: String) -> Unit
) : GLSurfaceView.Renderer {

    companion object {
        private const val FB_WIDTH = 640
        private const val FB_HEIGHT = 448

        private const val VERTEX_SHADER = """#version 300 es
            layout(location = 0) in vec2 aPos;
            layout(location = 1) in vec2 aUv;
            out vec2 vUv;
            void main() {
                vUv = aUv;
                gl_Position = vec4(aPos, 0.0, 1.0);
            }
        """

        private const val FRAGMENT_SHADER = """#version 300 es
            precision mediump float;
            in vec2 vUv;
            uniform sampler2D uTex;
            uniform int uFilterMode;
            out vec4 fragColor;
            void main() {
                vec4 c = texture(uTex, vUv);
                if (uFilterMode == 2) {
                    // Lightweight PS2 448i CRT scanline + subtle bezel vignette (fast on Mali-G52+)
                    float scan = 0.90 + 0.10 * sin(vUv.y * 448.0 * 3.14159265);
                    vec2 d = vUv - vec2(0.5);
                    float vig = 1.0 - dot(d, d) * 0.28;
                    c.rgb *= scan * vig;
                }
                fragColor = vec4(c.rgb, 1.0);
            }
        """
    }

    @Volatile
    var filterMode: VideoFilterMode = VideoFilterMode.BILINEAR

    private var program = 0
    private var textureId = 0
    private var filterUniform = -1
    private var texUniform = -1
    private var lastFilter = -1

    private val pixelBuffer: ByteBuffer =
        ByteBuffer.allocateDirect(FB_WIDTH * FB_HEIGHT * 4).order(ByteOrder.nativeOrder())

    private val quadVertices: FloatBuffer = ByteBuffer.allocateDirect(4 * 4 * 4)
        .order(ByteOrder.nativeOrder())
        .asFloatBuffer()
        .apply {
            // x, y, u, v (triangle strip)
            put(
                floatArrayOf(
                    -1f,  1f, 0f, 0f,
                    -1f, -1f, 0f, 1f,
                     1f,  1f, 1f, 0f,
                     1f, -1f, 1f, 1f
                )
            )
            position(0)
        }

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
        val vendor = GLES30.glGetString(GLES30.GL_VENDOR) ?: "Desconocido"
        val renderer = GLES30.glGetString(GLES30.GL_RENDERER) ?: "OpenGL ES 3.0"
        onGpuDetected(vendor, renderer)

        GLES30.glClearColor(0.03f, 0.04f, 0.08f, 1.0f)

        val vs = compileShader(GLES30.GL_VERTEX_SHADER, VERTEX_SHADER)
        val fs = compileShader(GLES30.GL_FRAGMENT_SHADER, FRAGMENT_SHADER)
        program = GLES30.glCreateProgram()
        GLES30.glAttachShader(program, vs)
        GLES30.glAttachShader(program, fs)
        GLES30.glLinkProgram(program)
        GLES30.glDeleteShader(vs)
        GLES30.glDeleteShader(fs)

        texUniform = GLES30.glGetUniformLocation(program, "uTex")
        filterUniform = GLES30.glGetUniformLocation(program, "uFilterMode")

        val ids = IntArray(1)
        GLES30.glGenTextures(1, ids, 0)
        textureId = ids[0]
        GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, textureId)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_S, GLES30.GL_CLAMP_TO_EDGE)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_T, GLES30.GL_CLAMP_TO_EDGE)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MIN_FILTER, GLES30.GL_LINEAR)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MAG_FILTER, GLES30.GL_LINEAR)

        pixelBuffer.position(0)
        GLES30.glTexImage2D(
            GLES30.GL_TEXTURE_2D, 0, GLES30.GL_RGBA,
            FB_WIDTH, FB_HEIGHT, 0,
            GLES30.GL_RGBA, GLES30.GL_UNSIGNED_BYTE, pixelBuffer
        )
    }

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
        GLES30.glViewport(0, 0, width, height)
    }

    override fun onDrawFrame(gl: GL10?) {
        GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, textureId)

        // Update GPU texture sampling when user switches filter mode
        val currentMode = filterMode.code
        if (currentMode != lastFilter) {
            val sampling = if (filterMode == VideoFilterMode.SHARP_NEAREST) {
                GLES30.GL_NEAREST
            } else {
                GLES30.GL_LINEAR
            }
            GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MIN_FILTER, sampling)
            GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MAG_FILTER, sampling)
            lastFilter = currentMode
        }

        // Upload updated 640x448 RGBA8888 framebuffer via direct ByteBuffer (zero GC allocation)
        pixelBuffer.position(0)
        if (NativeEmulator.nativeCopyFramebuffer(pixelBuffer)) {
            pixelBuffer.position(0)
            GLES30.glTexSubImage2D(
                GLES30.GL_TEXTURE_2D, 0, 0, 0,
                FB_WIDTH, FB_HEIGHT,
                GLES30.GL_RGBA, GLES30.GL_UNSIGNED_BYTE, pixelBuffer
            )
        }

        GLES30.glUseProgram(program)
        GLES30.glActiveTexture(GLES30.GL_TEXTURE0)
        GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, textureId)
        GLES30.glUniform1i(texUniform, 0)
        GLES30.glUniform1i(filterUniform, currentMode)

        quadVertices.position(0)
        GLES30.glEnableVertexAttribArray(0)
        GLES30.glVertexAttribPointer(0, 2, GLES30.GL_FLOAT, false, 16, quadVertices)

        quadVertices.position(2)
        GLES30.glEnableVertexAttribArray(1)
        GLES30.glVertexAttribPointer(1, 2, GLES30.GL_FLOAT, false, 16, quadVertices)

        GLES30.glDrawArrays(GLES30.GL_TRIANGLE_STRIP, 0, 4)

        GLES30.glDisableVertexAttribArray(0)
        GLES30.glDisableVertexAttribArray(1)
    }

    private fun compileShader(type: Int, src: String): Int {
        val shader = GLES30.glCreateShader(type)
        GLES30.glShaderSource(shader, src)
        GLES30.glCompileShader(shader)
        return shader
    }
}
