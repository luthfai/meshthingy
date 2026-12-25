// Tilt-driven fluid: a 2D FLIP simulation (particles carry the fluid, a MAC
// grid enforces incompressibility), after Matthias Mueller's "Ten Minute
// Physics" FLIP demo. Gravity comes from the LIS3DSH, so tilting the board
// sloshes the water around.
//
// Lever: CW / CCW = shake right / left, push = change look, hold = back.
#include <Arduino.h>
#include "apps.h"
#include "display.h"
#include "hw.h"
#include "input.h"
#include "pins.h"
#include "power.h"
#include "sensors.h"

namespace {

// Grid in cell units: 32 x 16 interior cells of 4 x 4 px, plus a solid border.
constexpr int NX = 34;
constexpr int NY = 18;
constexpr int CELLS = NX * NY;
constexpr int PX_PER_CELL = 4;

constexpr int MAX_PARTICLES = 640;
constexpr float RADIUS = 0.3f;      // particle radius, in cells
constexpr float FLIP_RATIO = 0.9f;  // 0 = viscous PIC, 1 = noisy FLIP
constexpr int PRESSURE_ITERS = 40;
constexpr int SEPARATE_ITERS = 2;
constexpr float OVER_RELAX = 1.9f;
constexpr int SUBSTEPS = 2;
constexpr float FRAME_DT = 1.0f / 30.0f;
constexpr float G_TO_CELLS = 60.0f;  // 1 g, in cells/s^2
constexpr float SHAKE = 12.0f;       // cells/s kick per lever click

enum : uint8_t { FLUID, AIR, SOLID };

// ~44 KB of state, allocated (in PSRAM) only while the app runs
struct State {
  float px[MAX_PARTICLES], py[MAX_PARTICLES], pvx[MAX_PARTICLES], pvy[MAX_PARTICLES];
  float u[CELLS], v[CELLS], du[CELLS], dv[CELLS], prevU[CELLS], prevV[CELLS];
  float solid[CELLS];  // 0 = wall, 1 = open
  float density[CELLS];
  uint8_t cellType[CELLS];
};
State *st = nullptr;
float *px, *py, *pvx, *pvy, *u, *v, *du, *dv, *prevU, *prevV, *solid, *density;
uint8_t *cellType;
int numParticles = 0;
float restDensity = 0;

// Spatial hash for particle separation
constexpr float P_SPACING = 2.2f * RADIUS;
constexpr int PNX = (int)(NX / P_SPACING) + 1;
constexpr int PNY = (int)(NY / P_SPACING) + 1;
constexpr int PCELLS = PNX * PNY;
struct Hash {
  int cellCount[PCELLS], firstInCell[PCELLS + 1], cellParticle[MAX_PARTICLES];
};
Hash *hash = nullptr;
int *cellCount, *firstInCell, *cellParticle;

bool allocate() {
  st = (State *)malloc(sizeof(State));
  hash = (Hash *)malloc(sizeof(Hash));
  if (!st || !hash) {
    free(st);
    free(hash);
    st = nullptr;
    hash = nullptr;
    return false;
  }
  px = st->px; py = st->py; pvx = st->pvx; pvy = st->pvy;
  u = st->u; v = st->v; du = st->du; dv = st->dv; prevU = st->prevU; prevV = st->prevV;
  solid = st->solid; density = st->density; cellType = st->cellType;
  cellCount = hash->cellCount; firstInCell = hash->firstInCell; cellParticle = hash->cellParticle;
  return true;
}

void release() {
  free(st);
  free(hash);
  st = nullptr;
  hash = nullptr;
}

constexpr size_t GRID_BYTES = CELLS * sizeof(float);

inline int idx(int i, int j) { return i * NY + j; }
inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
inline int clampi(int x, int lo, int hi) { return x < lo ? lo : (x > hi ? hi : x); }

void reset() {
  for (int i = 0; i < NX; i++)
    for (int j = 0; j < NY; j++)
      solid[idx(i, j)] = (i == 0 || i == NX - 1 || j == 0 || j == NY - 1) ? 0.0f : 1.0f;

  // Hexagonally packed block filling the bottom-left of the box
  const float dx = 2.0f * RADIUS;
  const float dy = dx * 0.866f;
  numParticles = 0;
  for (int row = 0; numParticles < MAX_PARTICLES; row++) {
    float y = (NY - 1) - RADIUS - row * dy;
    if (y < 1 + RADIUS) break;
    for (int col = 0; numParticles < MAX_PARTICLES; col++) {
      float x = 1 + RADIUS + col * dx + (row & 1 ? RADIUS : 0);
      if (x > 1 + 0.6f * (NX - 2)) break;
      px[numParticles] = x;
      py[numParticles] = y;
      pvx[numParticles] = pvy[numParticles] = 0;
      numParticles++;
    }
  }
  memset(u, 0, GRID_BYTES);
  memset(v, 0, GRID_BYTES);
  restDensity = 0;
}

void integrate(float dt, float gx, float gy) {
  for (int i = 0; i < numParticles; i++) {
    pvx[i] += dt * gx;
    pvy[i] += dt * gy;
    px[i] += dt * pvx[i];
    py[i] += dt * pvy[i];
  }
}

void separate() {
  memset(cellCount, 0, PCELLS * sizeof(int));
  for (int i = 0; i < numParticles; i++) {
    int xi = clampi((int)(px[i] / P_SPACING), 0, PNX - 1);
    int yi = clampi((int)(py[i] / P_SPACING), 0, PNY - 1);
    cellCount[xi * PNY + yi]++;
  }
  int sum = 0;
  for (int c = 0; c < PCELLS; c++) {
    sum += cellCount[c];
    firstInCell[c] = sum;
  }
  firstInCell[PCELLS] = sum;
  for (int i = 0; i < numParticles; i++) {
    int xi = clampi((int)(px[i] / P_SPACING), 0, PNX - 1);
    int yi = clampi((int)(py[i] / P_SPACING), 0, PNY - 1);
    cellParticle[--firstInCell[xi * PNY + yi]] = i;
  }

  const float minDist = 2.0f * RADIUS;
  const float minDist2 = minDist * minDist;
  for (int iter = 0; iter < SEPARATE_ITERS; iter++) {
    for (int i = 0; i < numParticles; i++) {
      int pxi = (int)(px[i] / P_SPACING);
      int pyi = (int)(py[i] / P_SPACING);
      for (int xi = max(pxi - 1, 0); xi <= min(pxi + 1, PNX - 1); xi++) {
        for (int yi = max(pyi - 1, 0); yi <= min(pyi + 1, PNY - 1); yi++) {
          int c = xi * PNY + yi;
          for (int k = firstInCell[c]; k < firstInCell[c + 1]; k++) {
            int j = cellParticle[k];
            if (j == i) continue;
            float dx = px[j] - px[i];
            float dy = py[j] - py[i];
            float d2 = dx * dx + dy * dy;
            if (d2 > minDist2 || d2 == 0) continue;
            float d = sqrtf(d2);
            float s = 0.5f * (minDist - d) / d;
            dx *= s;
            dy *= s;
            px[i] -= dx;
            py[i] -= dy;
            px[j] += dx;
            py[j] += dy;
          }
        }
      }
    }
  }
}

void collideWalls() {
  const float lo = 1 + RADIUS;
  const float hiX = NX - 1 - RADIUS;
  const float hiY = NY - 1 - RADIUS;
  for (int i = 0; i < numParticles; i++) {
    if (px[i] < lo) { px[i] = lo; pvx[i] = 0; }
    if (px[i] > hiX) { px[i] = hiX; pvx[i] = 0; }
    if (py[i] < lo) { py[i] = lo; pvy[i] = 0; }
    if (py[i] > hiY) { py[i] = hiY; pvy[i] = 0; }
  }
}

void updateDensity() {
  memset(density, 0, GRID_BYTES);
  for (int i = 0; i < numParticles; i++) {
    float x = clampf(px[i], 1, NX - 1) - 0.5f;
    float y = clampf(py[i], 1, NY - 1) - 0.5f;
    int x0 = (int)x, y0 = (int)y;
    float tx = x - x0, ty = y - y0;
    int x1 = min(x0 + 1, NX - 2), y1 = min(y0 + 1, NY - 2);
    float sx = 1 - tx, sy = 1 - ty;
    density[idx(x0, y0)] += sx * sy;
    density[idx(x1, y0)] += tx * sy;
    density[idx(x1, y1)] += tx * ty;
    density[idx(x0, y1)] += sx * ty;
  }
  if (restDensity == 0) {
    float sum = 0;
    int n = 0;
    for (int c = 0; c < CELLS; c++) {
      if (cellType[c] == FLUID) {
        sum += density[c];
        n++;
      }
    }
    if (n > 0) restDensity = sum / n;
  }
}

// Particle <-> grid velocity transfer for one staggered component.
void transfer(bool toGrid, bool vertical) {
  float *f = vertical ? v : u;
  float *prevF = vertical ? prevV : prevU;
  float *d = vertical ? dv : du;
  float *pv = vertical ? pvy : pvx;
  const float offX = vertical ? 0.5f : 0.0f;
  const float offY = vertical ? 0.0f : 0.5f;
  const int neighbour = vertical ? 1 : NY;  // cell on the other side of the face

  for (int i = 0; i < numParticles; i++) {
    float x = clampf(px[i], 1, NX - 1) - offX;
    float y = clampf(py[i], 1, NY - 1) - offY;
    int x0 = min((int)x, NX - 2), y0 = min((int)y, NY - 2);
    float tx = x - x0, ty = y - y0;
    int x1 = min(x0 + 1, NX - 2), y1 = min(y0 + 1, NY - 2);
    float sx = 1 - tx, sy = 1 - ty;
    float w0 = sx * sy, w1 = tx * sy, w2 = tx * ty, w3 = sx * ty;
    int n0 = idx(x0, y0), n1 = idx(x1, y0), n2 = idx(x1, y1), n3 = idx(x0, y1);

    if (toGrid) {
      f[n0] += pv[i] * w0; d[n0] += w0;
      f[n1] += pv[i] * w1; d[n1] += w1;
      f[n2] += pv[i] * w2; d[n2] += w2;
      f[n3] += pv[i] * w3; d[n3] += w3;
    } else {
      // Only sample faces next to fluid; faces between air cells hold no velocity.
      float v0 = (cellType[n0] != AIR || cellType[n0 - neighbour] != AIR) ? 1.0f : 0.0f;
      float v1 = (cellType[n1] != AIR || cellType[n1 - neighbour] != AIR) ? 1.0f : 0.0f;
      float v2 = (cellType[n2] != AIR || cellType[n2 - neighbour] != AIR) ? 1.0f : 0.0f;
      float v3 = (cellType[n3] != AIR || cellType[n3 - neighbour] != AIR) ? 1.0f : 0.0f;
      float wsum = v0 * w0 + v1 * w1 + v2 * w2 + v3 * w3;
      if (wsum > 0) {
        float pic = (v0 * w0 * f[n0] + v1 * w1 * f[n1] + v2 * w2 * f[n2] + v3 * w3 * f[n3]) / wsum;
        float corr = (v0 * w0 * (f[n0] - prevF[n0]) + v1 * w1 * (f[n1] - prevF[n1]) +
                      v2 * w2 * (f[n2] - prevF[n2]) + v3 * w3 * (f[n3] - prevF[n3])) / wsum;
        pv[i] = (1 - FLIP_RATIO) * pic + FLIP_RATIO * (pv[i] + corr);
      }
    }
  }

  if (toGrid) {
    for (int c = 0; c < CELLS; c++)
      if (d[c] > 0) f[c] /= d[c];
  }
}

void particlesToGrid() {
  memcpy(prevU, u, GRID_BYTES);
  memcpy(prevV, v, GRID_BYTES);
  memset(u, 0, GRID_BYTES);
  memset(v, 0, GRID_BYTES);
  memset(du, 0, GRID_BYTES);
  memset(dv, 0, GRID_BYTES);

  for (int c = 0; c < CELLS; c++) cellType[c] = solid[c] == 0 ? SOLID : AIR;
  for (int i = 0; i < numParticles; i++) {
    int c = idx(clampi((int)px[i], 0, NX - 1), clampi((int)py[i], 0, NY - 1));
    if (cellType[c] == AIR) cellType[c] = FLUID;
  }

  transfer(true, false);
  transfer(true, true);

  // Faces touching a wall keep their previous (zero) velocity
  for (int i = 0; i < NX; i++) {
    for (int j = 0; j < NY; j++) {
      int c = idx(i, j);
      bool wall = cellType[c] == SOLID;
      if (wall || (i > 0 && cellType[idx(i - 1, j)] == SOLID)) u[c] = prevU[c];
      if (wall || (j > 0 && cellType[idx(i, j - 1)] == SOLID)) v[c] = prevV[c];
    }
  }
}

void solvePressure() {
  memcpy(prevU, u, GRID_BYTES);
  memcpy(prevV, v, GRID_BYTES);
  for (int iter = 0; iter < PRESSURE_ITERS; iter++) {
    for (int i = 1; i < NX - 1; i++) {
      for (int j = 1; j < NY - 1; j++) {
        int c = idx(i, j);
        if (cellType[c] != FLUID) continue;
        int left = idx(i - 1, j), right = idx(i + 1, j), up = idx(i, j - 1), down = idx(i, j + 1);
        float sL = solid[left], sR = solid[right], sU = solid[up], sD = solid[down];
        float s = sL + sR + sU + sD;
        if (s == 0) continue;
        float div = u[right] - u[c] + v[down] - v[c];
        // Push particles out of over-dense cells so the volume doesn't drift
        if (restDensity > 0) {
          float excess = density[c] - restDensity;
          if (excess > 0) div -= excess;
        }
        float p = -div / s * OVER_RELAX;
        u[c] -= sL * p;
        u[right] += sR * p;
        v[c] -= sU * p;
        v[down] += sD * p;
      }
    }
  }
}

void step(float dt, float gx, float gy) {
  integrate(dt, gx, gy);
  separate();
  collideWalls();
  particlesToGrid();
  updateDensity();
  solvePressure();
  transfer(false, false);
  transfer(false, true);
}

// Render styles: 0 = 2x2 droplets, 1 = filled water surface, 2 = single pixels
void render(int style) {
  oled.clearBuffer();
  uint8_t *buf = oled.getBufferPtr();
  auto setPixel = [buf](int x, int y) {
    if ((unsigned)x < 128 && (unsigned)y < 64) buf[(y >> 3) * 128 + x] |= 1 << (y & 7);
  };

  if (style == 1) {
    for (int i = 1; i < NX - 1; i++) {
      for (int j = 1; j < NY - 1; j++) {
        if (restDensity > 0 && density[idx(i, j)] > 0.5f * restDensity) {
          oled.drawBox((i - 1) * PX_PER_CELL, (j - 1) * PX_PER_CELL, PX_PER_CELL, PX_PER_CELL);
        }
      }
    }
    return;
  }
  for (int i = 0; i < numParticles; i++) {
    int x = (int)((px[i] - 1) * PX_PER_CELL);
    int y = (int)((py[i] - 1) * PX_PER_CELL);
    setPixel(x, y);
    if (style == 0) {
      setPixel(x + 1, y);
      setPixel(x, y + 1);
      setPixel(x + 1, y + 1);
    }
  }
}

}  // namespace

void appFluid() {
  CpuFast fast;  // the simulation needs the full 240 MHz
  if (!allocate()) {
    const char *lines[] = {"Out of memory"};
    uiMessage("Fluid", lines, 1);
    return;
  }
  reset();
  int style = 0;
  float gx = 0, gy = G_TO_CELLS;

  while (true) {
    uint32_t frameStart = millis();

    switch (inputPoll()) {
      case Event::Back:
        release();
        return;
      case Event::Select:
        style = (style + 1) % 3;
        break;
      case Event::Down:  // CW
        for (int i = 0; i < numParticles; i++) pvx[i] += SHAKE, pvy[i] -= SHAKE * 0.5f;
        break;
      case Event::Up:  // CCW
        for (int i = 0; i < numParticles; i++) pvx[i] -= SHAKE, pvy[i] -= SHAKE * 0.5f;
        break;
      default:
        break;
    }

    float ax, ay, az;
    if (accelReadG(ax, ay, az)) {
      powerMotion(ax, ay, az);  // sloshing it around counts as use
      gx = GRAVITY_SCREEN_X(ax, ay, az) * G_TO_CELLS;
      gy = GRAVITY_SCREEN_Y(ax, ay, az) * G_TO_CELLS;
    }

    for (int s = 0; s < SUBSTEPS; s++) step(FRAME_DT / SUBSTEPS, gx, gy);
    render(style);
    uiSend();

    int32_t spare = (int32_t)(FRAME_DT * 1000) - (int32_t)(millis() - frameStart);
    if (spare > 0) delay(spare);
  }
}
