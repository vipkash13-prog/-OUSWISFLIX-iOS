/* The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user. */
/* The frame drawn offscreen on iOS. The glass under the bar, the sheets and Settings' cards is the page blurred; on
   Android it is made from a copy of the screen taken in the middle of the frame. On an iPhone that copy (and the screen
   it is read from) made each frame wait for the graphics chip: ~12 ms a frame, measured. Here the app draws each frame
   into a picture of its own (the scene), the glass reads that picture directly (no copy: ios_scene_tex), and the finished
   frame goes to the screen in one pass when it is shown (SDL_GL_SwapWindow, through dlshim.h). The pixels, and so the
   look, are the same. */
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui/gl.h"
#include "ui/gfx.h"
void gfx_state_reset(void);
#undef SDL_GL_SwapWindow
extern DECLSPEC void SDLCALL SDL_GL_SwapWindow(SDL_Window *window);
void glDiscardFramebufferEXT(GLenum target, GLsizei n, const GLenum *attachments); /* (in the iPhone SDK's glext.h; said here too for the check build's stand-in headers) */

static GfxTarget scene; static int sceneOn, sdlFbo = -1, off, direct; /* direct: frames drawn to the screen itself (the player: see sb_ios_swap) */
static GLuint prog, vbuf; static GLint aPos, uTex;
static int shader(GLenum type, const char *src) { GLuint s = glCreateShader(type); glShaderSource(s, 1, &src, NULL); glCompileShader(s); GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok); if (!ok) { glDeleteShader(s); return 0; } return (int)s; }
static int blit_ready(void) {
  if (prog) return 1;
  int vs = shader(GL_VERTEX_SHADER, "attribute vec2 p; varying vec2 v; void main() { v = p * 0.5 + 0.5; gl_Position = vec4(p, 0.0, 1.0); }");
  int fs = shader(GL_FRAGMENT_SHADER, "precision mediump float; varying vec2 v; uniform sampler2D t; void main() { gl_FragColor = texture2D(t, v); }");
  if (!vs || !fs) return 0; prog = glCreateProgram(); glAttachShader(prog, (GLuint)vs); glAttachShader(prog, (GLuint)fs); glBindAttribLocation(prog, 0, "p"); glLinkProgram(prog);
  GLint ok = 0; glGetProgramiv(prog, GL_LINK_STATUS, &ok); if (!ok) { glDeleteProgram(prog); prog = 0; return 0; }
  aPos = 0; uTex = glGetUniformLocation(prog, "t");
  static const float q[8] = { -1, -1, 1, -1, -1, 1, 1, 1 }; glGenBuffers(1, &vbuf); glBindBuffer(GL_ARRAY_BUFFER, vbuf); glBufferData(GL_ARRAY_BUFFER, sizeof q, q, GL_STATIC_DRAW);
  return 1;
}
/* the scene, sized as the drawable: made at the first frame and again after a turn or a resize */
/* the older graphics chips (A7 to A10, iPhone 5s to 7, iPads to the 7th): an iPad with an A10 ("Apple A10 GPU", iPadOS 16.1.1)
   reported the GPU's own address faults in its first frames drawn offscreen, then iOS's OpenGL stopped the app (1.2.1's
   crash d9bed65a, on the sign-in page's glass). There the frame is drawn to the screen and the glass copies it, as
   before the offscreen frame (SB_SCENE=1 tries the offscreen frame anyway, SB_NOSCENE=1 leaves it off everywhere) */
/* and every iPad: an A12X iPad on iPadOS 26.6.2 faulted the same way three times (1.2.1 crashes 1b076646, df6b7962,
   5990551d), its first frame (drawn to the screen, the glass copied) clean, the faults 40-80 ms after the offscreen frame
   began; the A10 iPad's the same. No iPhone has reported it (the owner's runs it every day) */
/* and now every device: an A13 iPhone on iOS 27.0.1 faulted the same way 40 ms after its offscreen frame began (1.2.1 crash
   92a3c927), the A12X iPad's signature in swapBuffers. Until the cause is known, no device draws offscreen; the first
   frame (drawn to the screen, the glass copied) was clean on all of them. SB_SCENE=1 turns it back on (development) */
static int old_gpu(void) { const char *r = (const char *)glGetString(GL_RENDERER); if (!r || getenv("SB_SCENE")) return 0;
  return 1;
  { extern const char *ios_form(void); if (!strcmp(ios_form(), "tablet")) return 1; }
  static const char *const OLD[] = { "A7 GPU", "A8 GPU", "A8X GPU", "A9 GPU", "A9X GPU", "A10 GPU", "A10X GPU", "PowerVR" };
  for (unsigned i = 0; i < sizeof OLD / sizeof OLD[0]; i++) if (strstr(r, OLD[i])) return 1; return 0; }
static void scene_fit(SDL_Window *w) {
  int dw = 0, dh = 0; SDL_GL_GetDrawableSize(w, &dw, &dh); if (dw <= 0 || dh <= 0) return;
  if (!sceneOn && old_gpu()) { if (sdlFbo < 0) { GLint f = 0; glGetIntegerv(GL_FRAMEBUFFER_BINDING, &f); sdlFbo = (int)f; } off = 1; gfx_set_screen_fbo((GLuint)sdlFbo);
    fprintf(stderr, "[ios] frames drawn to the screen, the glass copied from it (%s; the offscreen frame off on every device)\n", (const char *)glGetString(GL_RENDERER)); return; }
  if (sceneOn && scene.w == dw && scene.h == dh) return;
  if (sdlFbo < 0) { GLint f = 0; glGetIntegerv(GL_FRAMEBUFFER_BINDING, &f); sdlFbo = (int)f; } /* (SDL's own, bound while the first frame is shown) */
  if (sceneOn) gfx_target_free(&scene); sceneOn = gfx_target_create(&scene, dw, dh) && blit_ready();
  if (!sceneOn) { off = 1; gfx_set_screen_fbo((GLuint)sdlFbo); fprintf(stderr, "[ios] no offscreen frame: drawn to the screen (glass copied as before)\n"); return; }
  if (!direct) gfx_set_screen_fbo(scene.fbo); fprintf(stderr, "[ios] frames drawn offscreen at %dx%d (the glass reads them without a copy): texture %u, framebuffer %u\n", dw, dh, scene.tex, scene.fbo);
}
/* the scene's picture for the glass (0: none, the glass copies the screen as before) */
unsigned ios_scene_tex(int *w, int *h) { if (!sceneOn || direct) return 0; if (w) *w = scene.w; if (h) *h = scene.h; return scene.tex; }

void sb_ios_swap(SDL_Window *w) {
  { extern void ios_gl_guard(void); ios_gl_guard(); } /* (the app's own context: see plat_phone_ios.m) */
  if (off || getenv("SB_NOSCENE")) { SDL_GL_SwapWindow(w); return; }
  if (!sceneOn) { scene_fit(w); SDL_GL_SwapWindow(w); return; } /* (the first frame: drawn to the screen, the next ones offscreen) */
  { GLint cur = 0; glGetIntegerv(GL_FRAMEBUFFER_BINDING, &cur); static int n; if ((GLuint)cur != scene.fbo && getenv("SB_SCENEPROBE") && n++ < 30) fprintf(stderr, "[probe] at the end of the frame framebuffer %d is bound, not the frame's own %u (SDL's is %d)\n", (int)cur, scene.fbo, sdlFbo); } /* TEMPORARY */
  { static Uint32 at; if (getenv("SB_SCENEPROBE") && SDL_GetTicks() - at > 1000) { at = SDL_GetTicks(); /* TEMPORARY (device tests): solid pixels in the subtitle strip, in the frame as drawn */
      int x = 0, y = 0, w = scene.w, h = scene.h; /* (the whole frame, rows bottom-up) */ static unsigned char *px; if (!px) px = malloc((size_t)4096 * 4096 * 4); if (px && w <= 4096 && h <= 4096) { glReadPixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px); int solid = 0, white = 0; for (int i = 0; i < w * h; i++) { if (px[i * 4 + 3] > 200) solid++; if (px[i * 4] > 200 && px[i * 4 + 1] > 200 && px[i * 4 + 2] > 200) white++; }
        int top = -1, bot = -1, lft = w, rgt = -1, nonz = 0; for (int r = 0; r < h; r++) for (int c = 0; c < w; c++) { const unsigned char *q = px + ((size_t)r * w + c) * 4; if (q[3] > 0) nonz++; if (q[0] > 200 && q[1] > 200 && q[2] > 200 && q[3] > 200) { if (bot < 0) bot = r; top = r; if (c < lft) lft = c; if (c > rgt) rgt = c; } }
        fprintf(stderr, "[probe] whole frame: %d solid, %d white, %d not clear, of %d; white from row %d to %d, x %d-%d\n", solid, white, nonz, w * h, bot, top, lft, rgt); } } }
  if (direct) { SDL_GL_SwapWindow(w); gfx_state_reset(); gfx_invalidate_state(); scene_fit(w); goto mode; } /* (drawn to the screen itself: shown as it is) */
  /* the finished frame onto the screen: one pass, the screen's old contents not loaded (discarded) */
  glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)sdlFbo); glViewport(0, 0, scene.w, scene.h); glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND);
  { static const GLenum att[1] = { GL_COLOR_ATTACHMENT0 }; glDiscardFramebufferEXT(GL_FRAMEBUFFER, 1, att); }
  glUseProgram(prog); glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, scene.tex); glUniform1i(uTex, 0);
  glBindBuffer(GL_ARRAY_BUFFER, vbuf); glEnableVertexAttribArray((GLuint)aPos); glVertexAttribPointer((GLuint)aPos, 2, GL_FLOAT, GL_FALSE, 0, 0);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); glBindBuffer(GL_ARRAY_BUFFER, 0); glEnable(GL_BLEND);
  SDL_GL_SwapWindow(w);
  gfx_state_reset(); gfx_invalidate_state(); scene_fit(w); /* (the blit used its own program: gfx forgets which one is bound, or its next uniforms went to the blit's and one program kept the sideways view size after a turn: a block of Home undrawn) */ /* (the next frame draws into the scene again, resized if the drawable changed) */
mode:
  /* the player draws to the screen itself: its glass is made from the film's own copies, not from the page, so the
     offscreen frame buys it nothing; and its subtitles drawn into the offscreen frame never showed (cause not yet
     found: the lines were drawn, the frame held none of them). Every other page keeps the offscreen frame */
  { extern int player_shown(void); int want = player_shown() != 0; if (want != direct && sceneOn) { direct = want; gfx_set_screen_fbo(direct ? (GLuint)sdlFbo : scene.fbo); fprintf(stderr, "[ios] frames drawn %s\n", direct ? "to the screen (the player)" : "offscreen again"); } }
}
