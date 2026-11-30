// SPDX-License-Identifier: Apache-2.0
// Uses Moddable SDK 9.5 Piu/Poco APIs. Engine license is BSL-1.0.
#include "piuMC.h"
#include "xsmc.h"
#include <ft2build.h>
#include <freetype/freetype.h>
#include "commodettoPocoOutline.h"
#include "commodettoPocoBlit.h"
#include "avds-engine.h"
#include "avds-render.h"
#include "avds-outline.h"
#include "avds-raster.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#if ESP32
#include "esp_heap_caps.h"
#endif
#if !defined(modMicroseconds)
#include <time.h>
#endif

// Fixed storage uses FT_Pos's actual ABI size (32-bit MCU / 64-bit Linux).
typedef union { double alignment; uint8_t bytes[PocoOutlineByteLength(13,1)]; } AvdsOutline;
typedef struct {
 AvdsProgram *program, *safe;
 FT_Raster raster;
 AvdsVM vm;
 float state[AVDS_CONTEXT], context[AVDS_CONTEXT], safeContext[AVDS_CONTEXT], lastContext[AVDS_CONTEXT];
 int32_t commands[AVDS_COMMANDS][AVDS_STRIDE];
 AvdsOutline outlines[32];
 AvdsRenderFrame frame;
 uint16_t count, outlineCount, draws;
 uint32_t instructions, elapsed, evaluations, updates, ticks, preparations, rasterPasses, failures, geometryChanges;
 uint64_t vmUs, geometryUs, rasterSubmitUs, rasterUs, rasterStartUs, contextUs, stateUs, copiedBytes;
 uint64_t damagePixels;
 uint32_t damageUpdates, fullUpdates;
 AvdsError error;
 uint8_t enabled, paused, disposed, stateBreath, hasFrame;
} AvdsFaceState;
typedef struct AvdsFaceStruct AvdsFaceRecord, *AvdsFace;
typedef AvdsFace PiuAvdsFace;
struct AvdsFaceStruct {
 PiuHandlePart;
 PiuIdlePart;
 PiuBehaviorPart;
 PiuContentPart;
 AvdsFaceState *engine;
};
static const xsHostHooks hooks;
static uint32_t faceAllocations, vmAllocations;
static void *faceStorage(void) {
#if ESP32 && CONFIG_SPIRAM
 void *p=heap_caps_calloc(1,sizeof(AvdsFaceState),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 if (p) return p;
#endif
 return calloc(1,sizeof(AvdsFaceState));
}
static AvdsFace *checkedFace(xsMachine *the) {
 xsmcGetHostChunkValidate(xsThis,(void*)&hooks);
 return PIU(AvdsFace,xsThis);
}
static uint64_t nowUs(void) {
#if defined(modMicroseconds)
 return modMicroseconds();
#else
 return (uint64_t)((double)clock()*1000000/CLOCKS_PER_SEC);
#endif
}
static uint64_t durationUs(uint64_t start) {
#if defined(modMicroseconds)
 return (uint32_t)((uint32_t)nowUs()-(uint32_t)start);
#else
 return nowUs()-start;
#endif
}
static void readContext(xsMachine *the, xsSlot slot, float *copy) {
 void *input; xsUnsignedValue size;
 xsmcGetBufferReadable(slot,&input,&size);
 if (size!=AVDS_CONTEXT*sizeof(float)) xsRangeError("AVDS: context size");
 memcpy(copy,input,size);
 for (unsigned i=0;i<AVDS_CONTEXT;i++) if (!isfinite(copy[i])) xsRangeError("AVDS: non-finite context");
 if (copy[0]<1 || copy[0]>1024 || copy[1]<1 || copy[1]>1024 || copy[2]<=0) xsRangeError("AVDS: canvas range");
 if (copy[11]<0 || copy[11]>65535) xsRangeError("AVDS: background color range");
}
static void budgets(xsMachine *the, xsSlot a, xsSlot b, uint32_t *instructions, uint16_t *draws) {
 double i=xsmcToNumber(a), d=xsmcToNumber(b);
 if (!isfinite(i) || i<1 || i>50000 || i!=floor(i) || !isfinite(d) || d<1 || d>AVDS_COMMANDS || d!=floor(d))
  xsRangeError("AVDS: budget");
 *instructions=(uint32_t)i; *draws=(uint16_t)d;
}
static AvdsProgram *readProgram(xsMachine *the, xsSlot slot, AvdsError *error) {
 void *bytes; xsUnsignedValue size;
 xsmcGetBufferReadable(slot,&bytes,&size);
 return avds_program_create(bytes,size,error);
}
static void avatarStop(AvdsFace *self) {
 if ((*self)->flags & piuIdling) {
  (*self)->flags &= ~piuIdling;
  if ((*self)->application) PiuApplicationStopContent((*self)->application,(PiuContent*)self);
 }
}
static void avatarSync(AvdsFace *self) {
 AvdsFaceState *s=(*self)->engine;
 if (s && s->enabled && !s->paused && !s->disposed && (*self)->application && PiuContentIsShown(self)) {
  if (!((*self)->flags & piuIdling)) {
   (*self)->flags |= piuIdling;
   PiuApplicationStartContent((*self)->application,(PiuContent*)self);
  }
 } else avatarStop(self);
}
// Outline geometry is built directly in bounded storage, using the same 26.6
// four-cubic circle as CanvasPath.arc(0, 2*pi). No JS paths, Shapes or Skins.
static void buildOutline(AvdsOutline *storage, const int32_t *c) {
 int32_t coordinates[26]; uint8_t pointTags[13];
 unsigned n=avds_outline_points(c,coordinates,pointTags);
 PocoOutline o=(PocoOutline)storage->bytes;
 memset(storage,0,sizeof(*storage)); o->n_points=n; o->n_contours=1;
 FT_Pos *p=(FT_Pos*)(storage->bytes+sizeof(PocoOutlineRecord));
 uint16_t *contour=(uint16_t*)(p+n*2);
 uint8_t *tags=(uint8_t*)(contour+1);
 *contour=(uint16_t)(n-1);
 for (unsigned i=0;i<n*2;i++) p[i]=(FT_Pos)coordinates[i];
 memcpy(tags,pointTags,n);
}

static int drawable(const int32_t *c) {
 return c[0]==AVDS_TRIANGLE || (c[0]==AVDS_CIRCLE && c[3]>0) || (c[0]==AVDS_RECT && c[3]>0 && c[4]>0);
}
static void evaluate(AvdsFace *self) {
 AvdsFaceState *s=(*self)->engine;
 if (!s || s->paused || s->disposed) return;
 uint64_t contextStart=nowUs();
 memcpy(s->context,s->state,sizeof(s->context)); s->copiedBytes+=sizeof(s->context);
 s->context[3]=(float)s->elapsed;
 float breath=(float)sin((s->elapsed*2*3.14159265358979323846)/4000);
 if (!s->stateBreath || s->error) s->context[4]=breath;
 unsigned t=s->elapsed%4000;
 double blink=!s->enabled || t<2800?1:t<2890?1-(t-2800)/90.0:t<2935?0:t<3135?(t-2935)/200.0:1;
 s->context[5]=(float)(s->state[5]*blink);
 if (s->error) {
  memcpy(s->context+12,s->safeContext+12,(AVDS_CONTEXT-12)*sizeof(float));
  s->context[2]=s->safeContext[2]; s->context[31]=s->context[8];
 }
 s->contextUs+=durationUs(contextStart);
 if (s->hasFrame && !memcmp(s->context,s->lastContext,sizeof(s->context))) return;
 s->preparations++;
 uint64_t start=nowUs(); s->evaluations++;
 AvdsError e=avds_run(&s->vm,s->error?s->safe:s->program,s->context,s->error?12000:s->instructions,s->error?AVDS_COMMANDS:s->draws);
 unsigned primitives=0;
 if (!e) for (unsigned i=0;i<s->vm.count;i++) if (s->vm.commands[i][0]<AVDS_BEGIN) primitives++;
 if (!e && primitives>32) e=AVDS_PRIMITIVES;
 if (e && !s->error) {
  s->error=e; s->failures++;
  s->context[4]=breath;
  memcpy(s->context+12,s->safeContext+12,(AVDS_CONTEXT-12)*sizeof(float));
  s->context[2]=s->safeContext[2]; s->context[31]=s->context[8];
  s->evaluations++;
  e=avds_run(&s->vm,s->safe,s->context,12000,AVDS_COMMANDS);
  primitives=0;
  if (!e) for (unsigned i=0;i<s->vm.count;i++) if (s->vm.commands[i][0]<AVDS_BEGIN) primitives++;
  if (!e && primitives>32) e=AVDS_PRIMITIVES;
 }
 s->vmUs+=durationUs(start);
 if (e) return; // Last complete frame remains visible; no partial publication.
 start=nowUs();
 AvdsRenderFrame next;
 // VM already validates groups/coordinates and the primitive limit. Keep the
 // published frame atomic even if independent render validation ever fails.
 if (avds_render_prepare(s->vm.commands,s->vm.count,(int32_t)s->context[0],(int32_t)s->context[1],&next)) return;
 int full=!s->hasFrame || s->lastContext[11]!=s->context[11];
 AvdsRect damage=full?(AvdsRect){0,0,(int32_t)s->context[0],(int32_t)s->context[1]}:
  avds_render_damage(s->commands,&s->frame,s->vm.commands,&next);
 unsigned outline=0;
 unsigned oldOutline=0;
 for (unsigned i=0;i<s->vm.count;i++) {
  const int32_t *c=s->vm.commands[i];
  const int32_t *previous=s->commands[i];
  int previousDrawable=i<s->count && drawable(previous);
  if (drawable(c)) {
   // Stable slots reuse their exact geometry. Rebuild on index shifts, including
   // preceding zero-size primitives; earlier writes only touch lower new slots.
   if (!s->hasFrame || !previousDrawable || oldOutline!=outline || memcmp(c,previous,7*sizeof(int32_t))) {
    buildOutline(s->outlines+outline,c); s->geometryChanges++;
   }
   outline++;
  }
  if (previousDrawable) oldOutline++;
  if (!s->hasFrame || i>=s->count || memcmp(c,previous,sizeof(s->commands[0]))) {
   memcpy(s->commands[i],c,sizeof(s->commands[0])); s->copiedBytes+=sizeof(s->commands[0]);
  }
 }
 s->outlineCount=outline; s->count=s->vm.count;
 for (unsigned i=0;i<next.count;i++) {
  const AvdsPrimitive *a=s->frame.primitives+i,*b=next.primitives+i;
  if (i>=s->frame.count || a->command!=b->command || memcmp(&a->clip,&b->clip,2*sizeof(AvdsRect))) {
   s->frame.primitives[i]=*b; s->copiedBytes+=sizeof(*b);
  }
 }
 s->frame.count=next.count;
 memcpy(s->lastContext,s->context,sizeof(s->context)); s->copiedBytes+=sizeof(s->context); s->hasFrame=1;
 s->geometryUs+=durationUs(start);
 if (damage.w && damage.h) {
  PiuRectangleRecord area;
  PiuRectangleSet(&area,damage.x,damage.y,damage.w,damage.h);
  s->damageUpdates++; s->fullUpdates+=full; s->damagePixels+=(uint64_t)damage.w*damage.h;
  PiuContentInvalidate(self,&area);
 }
}
static PocoColor color(Poco poco, uint16_t c) {
 unsigned r=(c>>11)&31,g=(c>>5)&63,b=c&31;
 uint8_t red=(r<<3)|(r>>2), green=(g<<2)|(g>>4), blue=(b<<3)|(b>>2);
 return PocoMakeColor(poco,red,green,blue);
}
#if mxInstrument
typedef struct { AvdsFaceState *state; uint8_t after; } RasterMarker;
static void rasterMarker(Poco poco, uint8_t *data, PocoPixel *dst, PocoDimension w, PocoDimension h, uint8_t phase) {
 RasterMarker marker; memcpy(&marker,data,sizeof(marker));
 (void)poco; (void)dst; (void)w; (void)h; (void)phase;
 if (marker.after) marker.state->rasterUs+=durationUs(marker.state->rasterStartUs);
 else marker.state->rasterStartUs=nowUs();
}
static void submitMarker(Poco poco, AvdsFaceState *state, uint8_t after,
 PocoCoordinate x, PocoCoordinate y, PocoDimension w, PocoDimension h) {
 // External commands require caller-provided rotation and clipping, unlike fill.
 rotateCoordinatesAndDimensions(poco->width,poco->height,x,y,w,h);
 PocoCoordinate right=x+w,bottom=y+h;
 if (x<poco->x) x=poco->x;
 if (y<poco->y) y=poco->y;
 if (right>poco->xMax) right=poco->xMax;
 if (bottom>poco->yMax) bottom=poco->yMax;
 if (right<=x || bottom<=y) return;
 RasterMarker marker={state,after};
 PocoDrawExternal(poco,rasterMarker,(uint8_t*)&marker,sizeof(marker),x,y,right-x,bottom-y);
}
#endif
#if kCommodettoBitmapRGB565LE == kPocoPixelFormat
typedef struct {
 FT_Raster raster;
 PocoOutline outline;
 int x,y;
 uint16_t color;
} AvdsPocoBand;
static void paintBand(Poco poco,uint8_t *refcon,PocoPixel *dst,PocoDimension w,PocoDimension h,uint8_t phase) {
 AvdsPocoBand band;
 memcpy(&band,refcon,sizeof(band));
 FT_Vector *points=(FT_Vector *)(band.outline+1);
 unsigned short count=band.outline->n_points;
 unsigned short *contour=(unsigned short *)(points+count);
 avds_raster_shape(band.raster,(AvdsRgb565Band){dst,band.x,band.y,w,h,poco->rowBytes/2},
                   points,(unsigned char *)(contour+1),count,band.color);
 band.y+=h;
 memcpy(refcon,&band,sizeof(band));
 (void)phase;
}
static void submitShape(Poco poco,FT_Raster raster,PocoOutline outline,uint16_t color,int dx,int dy) {
#if (90 == kPocoRotation)
 int tx=dx; dx=-dy; dy=tx;
#elif (180 == kPocoRotation)
 dx=-dx; dy=-dy;
#elif (270 == kPocoRotation)
 int tx=dx; dx=dy; dy=-tx;
#endif
 int x=outline->xMin+dx, y=outline->yMin+dy;
 int right=x+outline->w, bottom=y+outline->h;
 if (x<poco->x) x=poco->x;
 if (y<poco->y) y=poco->y;
 if (right>poco->xMax) right=poco->xMax;
 if (bottom>poco->yMax) bottom=poco->yMax;
 if (right<=x || bottom<=y) return;
 AvdsPocoBand band={raster,outline,x-dx,y-dy,color};
 PocoDrawExternal(poco,paintBand,(uint8_t *)&band,sizeof(band),x,y,right-x,bottom-y);
}
#endif
static void drawAux(void *it, PiuView *view, PiuCoordinate x, PiuCoordinate y, PiuDimension w, PiuDimension h) {
 AvdsFace *self=it; AvdsFaceState *s=(*self)->engine;
 if (!s || s->disposed || !s->hasFrame) return;
 uint64_t start=nowUs(); Poco poco=(*view)->poco;
#if mxInstrument
 submitMarker(poco,s,0,x,y,w,h);
#endif
 PocoRectangleFill(poco,color(poco,(uint16_t)s->lastContext[11]),255,x,y,w,h);
 // Clear the damaged pixels first, then replay ALL intersecting primitives in
 // source order. Unchanged foreground/background masks must be replayed too.
 for (unsigned i=0;i<s->frame.count;i++) {
  const AvdsPrimitive *p=s->frame.primitives+i;
  if (!p->bounds.w || !p->bounds.h) continue;
  // ClipPush can return false both for an empty intersection and for stack
  // exhaustion. Only pop if it actually pushed (SDK 9.5 contract).
  uint8_t depth=poco->stackDepth;
  if (PocoClipPush(poco,x+p->clip.x,y+p->clip.y,p->clip.w,p->clip.h)) {
   PocoOutline o=(PocoOutline)s->outlines[i].bytes;
#if (90 == kPocoRotation) || (180 == kPocoRotation) || (270 == kPocoRotation)
   PocoOutlineRotate(o,poco->width,poco->height);
#endif
   // SDK Outline CBoxes and coordinates are 16-bit. Full primitive extents
   // can exceed that even with valid int16 operands. The conservative visible
   // box is always canvas-sized; retain full FT geometry for identical AA.
   PocoCoordinate bx=p->bounds.x,by=p->bounds.y;
   PocoDimension bw=p->bounds.w,bh=p->bounds.h;
   rotateCoordinatesAndDimensions(poco->width,poco->height,bx,by,bw,bh);
   o->xMin=bx; o->yMin=by; o->w=bw; o->h=bh; o->cboxValid=1;
#if kCommodettoBitmapRGB565LE == kPocoPixelFormat
   submitShape(poco,s->raster,o,(uint16_t)s->commands[p->command][7],x,y);
#else
   PocoOutlineFill(poco,color(poco,(uint16_t)s->commands[p->command][7]),255,o,x,y);
#endif
  }
  if (poco->stackDepth!=depth) PocoClipPop(poco);
 }
#if mxInstrument
 submitMarker(poco,s,1,x,y,w,h);
#endif
 s->rasterPasses++; s->rasterSubmitUs+=durationUs(start);
}
static void avatarDraw(void *it, PiuView *view, PiuRectangle area) {
 AvdsFace *self=it;
 if (!(*self)->engine || (*self)->engine->disposed) return;
 PiuViewPushClip(view,0,0,(*self)->bounds.width,(*self)->bounds.height);
 PiuViewDrawContent(view,drawAux,it,0,0,(*self)->bounds.width,(*self)->bounds.height);
 PiuViewPopClip(view);
}
static void avatarIdle(void *it, PiuInterval interval) {
 AvdsFace *self=it; AvdsFaceState *s=(*self)->engine;
 if (!s || s->disposed || s->paused || !s->enabled || !PiuContentIsShown(self)) { avatarStop(self); return; }
 s->ticks++; s->elapsed+=(uint32_t)(interval<0?0:interval>100?100:interval);
 PiuContentUseIdle(self)->time+=interval;
 evaluate(self);
}
static void avatarBind(void *it, PiuApplication *app, PiuView *view) { PiuContentBind(it,app,view); avatarSync(it); }
static void avatarUnbind(void *it, PiuApplication *app, PiuView *view) { avatarStop(it); PiuContentUnbind(it,app,view); }
static void avatarShown(void *it, PiuBoolean show) { PiuContentShown(it,show); avatarSync(it); }
static void avatarDestroy(void *it) {
 AvdsFace s=it;
 if (s->engine) { avds_raster_close(s->engine->raster); avds_program_delete(s->engine->program); avds_program_delete(s->engine->safe); free(s->engine); faceAllocations--; }
}
static const PiuDispatchRecord dispatch={"AvatarNative",avatarBind,PiuContentCascade,avatarDraw,
 PiuContentFitHorizontally,PiuContentFitVertically,PiuContentHit,avatarIdle,PiuContentInvalidate,
 PiuContentMeasureHorizontally,PiuContentMeasureVertically,PiuContentPlace,NULL,NULL,
 PiuContentReflow,PiuContentShowing,avatarShown,PiuContentSync,avatarUnbind,PiuContentUpdate};
static const xsHostHooks hooks={avatarDestroy,PiuContentMark,NULL};
void xs_avds_face_create(xsMachine *the) {
 xsmcVars(4); xsmcSetHostChunk(xsThis,NULL,sizeof(AvdsFaceRecord));
 AvdsFace *self=PIU(AvdsFace,xsThis);
 (*self)->the=the; (*self)->reference=xsmcToReference(xsThis);
 xsSetHostHooks(xsThis,(xsHostHooks*)&hooks); (*self)->dispatch=(PiuDispatch)&dispatch;
 (*self)->recordSize=PiuRecordSize(sizeof(AvdsFaceRecord)); (*self)->flags=piuVisible;
 PiuContentDictionary(the,self);
 PiuContentUseIdle(self)->interval=33;
}
void xs_avds_face_initialize(xsMachine *the) {
 AvdsFace *self=checkedFace(the);
 if ((*self)->engine) xsUnknownError("AVDS: already initialized");
 // Attach before any throwing binding call so GC owns every acquired resource.
 AvdsFaceState *s=faceStorage(); if (!s) xsUnknownError("AVDS: allocation"); (*self)->engine=s; faceAllocations++;
 readContext(the,xsArg(2),s->state); readContext(the,xsArg(3),s->safeContext);
 if (memcmp(s->state,s->safeContext,3*sizeof(float))) xsRangeError("AVDS: fallback geometry");
 budgets(the,xsArg(4),xsArg(5),&s->instructions,&s->draws);
 AvdsError e; s->safe=readProgram(the,xsArg(1),&e); if (!s->safe) xsUnknownError("AVDS: invalid safe program");
#if kCommodettoBitmapRGB565LE == kPocoPixelFormat
 s->raster=avds_raster_open(PocoOutlineFTMemory());
 if (!s->raster) xsUnknownError("AVDS: raster memory");
#endif
 s->program=readProgram(the,xsArg(0),&s->error);
 if (s->error) s->failures++;
 s->enabled=1; s->stateBreath=xsmcToBoolean(xsArg(6)); evaluate(self); avatarSync(self);
}
static AvdsFaceState *state(xsMachine *the, AvdsFace *self) {
 AvdsFaceState *s=(*self)->engine; if (!s || s->disposed) xsUnknownError("AVDS: disposed"); return s;
}
void xs_avds_face_context(xsMachine *the) {
 AvdsFace *self=checkedFace(the); AvdsFaceState *s=state(the,self); float ctx[AVDS_CONTEXT];
 uint64_t start=nowUs();
 readContext(the,xsArg(0),ctx);
 if (memcmp(ctx,s->safeContext,3*sizeof(float))) xsRangeError("AVDS: immutable geometry");
 memcpy(s->state,ctx,sizeof(ctx)); s->copiedBytes+=sizeof(ctx)*2; s->updates++;
 s->stateUs+=durationUs(start);
 // Visible animation has one native evaluation clock. Host state writes are
 // coalesced into its next tick; stopped/unbound faces prepare immediately.
 if (!s->enabled || !(*self)->application) evaluate(self);
}
void xs_avds_face_motions(xsMachine *the) { AvdsFace *self=checkedFace(the); state(the,self)->enabled=xsmcToBoolean(xsArg(0)); avatarSync(self); evaluate(self); }
void xs_avds_face_invalidate(xsMachine *the) {
 AvdsFace *self=checkedFace(the); PiuRectangleRecord area;
 PiuRectangleSet(&area,xsmcToInteger(xsArg(0)),xsmcToInteger(xsArg(1)),xsmcToInteger(xsArg(2)),xsmcToInteger(xsArg(3)));
 PiuContentInvalidate(self,&area);
}
void xs_avds_face_pause(xsMachine *the) { AvdsFace *self=checkedFace(the); state(the,self)->paused=xsmcToBoolean(xsArg(0)); avatarSync(self); evaluate(self); }
void xs_avds_face_close(xsMachine *the) {
 AvdsFace *self=checkedFace(the); avatarStop(self);
 if ((*self)->engine) (*self)->engine->disposed=1;
 PiuContentInvalidate(self,NULL); (*self)->flags&=~piuVisible;
 // Keep data alive until the Piu host object is collected. Pending avatarDraw lists
 // may still contain this content's handle; disposal never frees their pointers.
}
void xs_avds_face_snapshot(xsMachine *the) {
 AvdsFace *self=checkedFace(the); AvdsFaceState *s=state(the,self);
 void *ctx,*cmd; xsUnsignedValue a,b;
 xsmcGetBufferWritable(xsArg(0),&ctx,&a); xsmcGetBufferWritable(xsArg(1),&cmd,&b);
 if (a!=sizeof(s->context) || b<sizeof(s->commands)) xsRangeError("AVDS: snapshot size");
 memcpy(ctx,s->hasFrame?s->lastContext:s->context,a);
 memcpy(cmd,s->commands,sizeof(s->commands)); xsResult=xsInteger(s->count);
}
void xs_avds_face_failure(xsMachine *the) {
 AvdsFace *self=checkedFace(the); AvdsFaceState *s=(*self)->engine;
 if (s && s->error) xsResult=xsString(avds_error_string(s->error));
}
void xs_avds_face_stats(xsMachine *the) {
 AvdsFace *self=checkedFace(the); AvdsFaceState *s=(*self)->engine;
 if (!s) return; xsmcVars(1); xsResult=xsmcNewObject();
#define STAT(name,value) do { xsmcSetNumber(xsVar(0),(double)(value)); xsmcSet(xsResult,xsID(name),xsVar(0)); } while (0)
 STAT("evaluations",s->evaluations); STAT("updates",s->updates); STAT("ticks",s->ticks);
 STAT("preparations",s->preparations); STAT("rasterPasses",s->rasterPasses); STAT("failures",s->failures);
 STAT("geometryChanges",s->geometryChanges); STAT("vmUs",s->vmUs); STAT("geometryUs",s->geometryUs);
 STAT("rasterSubmitUs",s->rasterSubmitUs); STAT("elapsed",s->elapsed); STAT("nativeBytes",sizeof(*s));
 STAT("rasterUs",s->rasterUs);
 STAT("contextUs",s->contextUs); STAT("stateUs",s->stateUs); STAT("copiedBytes",s->copiedBytes);
 STAT("damagePixels",s->damagePixels); STAT("damageUpdates",s->damageUpdates); STAT("fullUpdates",s->fullUpdates);
 STAT("instructions",s->vm.steps); STAT("commands",s->count); STAT("disposed",s->disposed);
#undef STAT
}
typedef struct { AvdsProgram *program; AvdsVM vm; uint32_t instructions, runs; uint16_t draws; uint64_t vmUs; } AvdsVMState;
void xs_avds_vm_delete(void *it) { AvdsVMState *s=it; if (s) { avds_program_delete(s->program); free(s); vmAllocations--; } }
void xs_avds_vm_create(xsMachine *the) {
 AvdsVMState *s=calloc(1,sizeof(*s)); if (!s) xsUnknownError("AVDS: allocation"); xsmcSetHostData(xsThis,s); vmAllocations++;
 budgets(the,xsArg(1),xsArg(2),&s->instructions,&s->draws);
 AvdsError e; s->program=readProgram(the,xsArg(0),&e);
 if (!s->program) xsRangeError("AVDS: %s",avds_error_string(e));
}
void xs_avds_vm_run(xsMachine *the) {
 AvdsVMState *s=xsmcGetHostDataValidate(xsThis,xs_avds_vm_delete); if (!s || !s->program) xsUnknownError("AVDS: disposed");
 float ctx[AVDS_CONTEXT]; readContext(the,xsArg(0),ctx);
 void *commands; xsUnsignedValue n; xsmcGetBufferWritable(xsArg(1),&commands,&n);
 if (n<sizeof(s->vm.commands)) xsRangeError("AVDS: commands size");
 uint64_t start=nowUs();
 AvdsError e=avds_run(&s->vm,s->program,ctx,s->instructions,s->draws);
 s->vmUs+=durationUs(start); s->runs++;
 if (e) xsRangeError("AVDS: %s",avds_error_string(e));
 memcpy(commands,s->vm.commands,s->vm.count*sizeof(s->vm.commands[0])); xsResult=xsInteger(s->vm.count);
}
void xs_avds_vm_steps(xsMachine *the) { AvdsVMState *s=xsmcGetHostDataValidate(xsThis,xs_avds_vm_delete); if (!s) xsUnknownError("AVDS: disposed"); xsResult=xsInteger(s->vm.steps); }
void xs_avds_vm_stats(xsMachine *the) {
 AvdsVMState *s=xsmcGetHostDataValidate(xsThis,xs_avds_vm_delete); if (!s) xsUnknownError("AVDS: disposed");
 xsmcVars(1); xsResult=xsmcNewObject();
 xsmcSetNumber(xsVar(0),(double)s->vmUs); xsmcSet(xsResult,xsID("vmUs"),xsVar(0));
 xsmcSetUnsigned(xsVar(0),s->runs); xsmcSet(xsResult,xsID("runs"),xsVar(0));
}
void xs_avds_vm_close(xsMachine *the) { AvdsVMState *s=xsmcGetHostDataValidate(xsThis,xs_avds_vm_delete); xsmcSetHostData(xsThis,NULL); xs_avds_vm_delete(s); }
void xs_avds_allocations(xsMachine *the) {
 xsmcVars(1); xsResult=xsmcNewObject();
 xsmcSetUnsigned(xsVar(0),faceAllocations); xsmcSet(xsResult,xsID("faces"),xsVar(0));
 xsmcSetUnsigned(xsVar(0),vmAllocations); xsmcSet(xsResult,xsID("vms"),xsVar(0));
}
