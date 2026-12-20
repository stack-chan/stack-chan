#include "xs.h"
#include "xsmc.h"
#include <emscripten.h>

EM_JS_DEPS(stackchan_scene_studio, "$lengthBytesUTF8,$stringToUTF8");

static xsMachine* studioMachine;
static xsSlot studioListener;

EM_JS(int, sceneStudioFrameLength, (), {
	const state = stackchanRuntime.state;
	if (state.sceneStudio !== true || typeof state.sceneStudioFrame !== 'string')
		return 0;
	const length = lengthBytesUTF8(state.sceneStudioFrame);
	if (!length || length > 4096) {
		delete state.sceneStudioFrame;
		return 0;
	}
	return length;
});

EM_JS(void, copySceneStudioFrame, (char* buffer, int capacity), {
	const state = stackchanRuntime.state;
	stringToUTF8(state.sceneStudioFrame, buffer, capacity);
	delete state.sceneStudioFrame;
});

void xs_stackchan_scene_studio_enabled(xsMachine* the)
{
	xsmcSetBoolean(xsResult, EM_ASM_INT({
		return stackchanRuntime.state.sceneStudio === true;
	}));
}

void xs_stackchan_scene_studio_listen(xsMachine* the)
{
	if (studioMachine)
		xsUnknownError("Scene Studio listener already registered");
	studioMachine = the;
	studioListener = xsThis;
	xsRemember(studioListener);
	xsmcSetHostData(xsThis, the);
}

void xs_stackchan_scene_studio_close(xsMachine* the)
{
	if (xsmcGetHostData(xsThis)) {
		xsForget(studioListener);
		studioMachine = NULL;
		xsmcSetHostData(xsThis, NULL);
	}
}

void xs_stackchan_scene_studio_destroy(void* data)
{
	// The SDK can tear down the VM directly when the browser restarts it.
	if (data == studioMachine)
		studioMachine = NULL;
}

EMSCRIPTEN_KEEPALIVE void stackchanSceneStudioUpdate(void)
{
	if (!studioMachine)
		return;
	int length = sceneStudioFrameLength();
	if (!length)
		return;

	// The browser calls this outside the XS stack, alongside the SDK idle pump.
	xsBeginHost(studioMachine);
	xsmcVars(1);
	xsmcSetStringBuffer(xsVar(0), NULL, length);
	copySceneStudioFrame(xsmcToString(xsVar(0)), length + 1);
	xsCall1(studioListener, xsID("receive"), xsVar(0));
	xsEndHost(studioMachine);
}
