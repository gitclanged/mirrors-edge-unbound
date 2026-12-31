#include "../src/core/order.h"
#include "../src/core/services.h"
#include <cassert>
#include <initializer_list>
using namespace ub;
using namespace ub::parts;

int main() {
    Services links{};
    int fake;
    assert(!links.Offer("pieces", &fake) && links.invalid);
    links = {};
    links.phase = Services::Early;
    assert(links.Offer("pieces", &fake));
    assert(!links.Want("pieces") && links.invalid);
    links.invalid = false;
    links.phase = Services::Sealed;
    assert(!links.Want("pieces") && links.invalid);
    links.invalid = false;
    links.phase = Services::Ready;
    assert(links.Want("pieces") == &fake && !links.Want("missing") && !links.invalid);
    assert(!links.Offer("missing", &fake) && links.invalid);
    for (unsigned subset = 0; subset <= Players; ++subset) {
        // Optional services stay empty when their provider is left out.
        Services selected;
        selected.phase = Services::Early;
        if (subset & Glass) assert(selected.Offer("DebrisPieces", &fake));
        selected.phase = Services::Ready;
        if (subset & Interface) assert(selected.Want("DebrisPieces") == ((subset & Glass) ? &fake : nullptr));
        assert(!selected.invalid);
        // Feed the real table backwards, including an unknown name, then verify
        // the callback objects themselves and not just the spelling of the names.
        Module nodes[_countof(order)]{};
        Module unknown{"NoSuchModule"};
        Module* head = &unknown;
        for (unsigned i = 0; i < _countof(order); ++i) {
            nodes[i].name = order[i].name;
            nodes[i].next = head;
            head = &nodes[i];
        }
        head = Sort(head, Core | subset);
        auto included = [head](const char* name) {
            for (auto m = head; m; m = m->next) if (!strcmp(name, m->name)) return true;
            return false;
        };
        assert(included("Renderer") == !!(subset & (Rate | Speed | Graphics | Interface)));
        assert(included("LoadAlso"));
        assert(included("WindowMessages") && included("SlowFrames"));
        assert(included("CloseRequest") == !!(subset & Interface));
        assert(included("Sound") == !!(subset & Sound));
        assert(included("Supersampling") == !!(subset & Speed));
        assert(included("Bloom") == !!(subset & Graphics));
        assert(included("CameraMotion") == !!(subset & Rate));
        assert(included("ExactClock") == !!(subset & Rate));
        assert(included("MouseSpeed") == !!(subset & Interface));
        assert(included("SharpHUD") == !!(subset & Interface));
        assert(included("Saves") == !!(subset & Interface));
        for (const char* feature : {"OfflineTrials","Practice","Countdown","QuickKeys","UnlockTrials"})
            assert(included(feature) == !!(subset & Interface));
        assert(included("ParticleReset") == included("Renderer"));
        if (subset & Glass) assert(included("Debris") && included("Glide") && included("EffectsCores"));
        if (subset & Rate) assert(included("Glide") && included("EffectsCores") && included("MouseTurn") && included("XInput"));
        if (subset & Interface) assert(included("XInput") && included("MouseTurn"));
        if (subset & Speed) assert(included("EffectsCores"));
        if (subset == Glass) assert(!included("EffectsPhysics") && !included("Smooth") && !included("Renderer"));
        for (unsigned i = 0; i < _countof(order); ++i) {
            if (!(order[i].hosts & (Core | subset))) continue;
            assert(order[i].owner & (Core | subset));
            assert(head == &nodes[i]);
            head = head->next;
        }
        assert(!head);
    }
    assert(Lookup("MouseTurn")->hosts == (Rate | Interface));
    assert(Lookup("XInput")->hosts == (Rate | Interface));
    assert(!strcmp(Parent("MouseTurn"), "Mouse") && !strcmp(Parent("XInput"), "Input"));
    assert(Lookup("EffectsCores")->hosts == (Rate | Speed | Glass));
    assert(Lookup("WorldChange")->owner == Core);
    assert(Lookup("LessRenderWork") < Lookup("GlassReflections"));
    assert(Lookup("FrameRateCounter") < Lookup("Debris"));
    assert(Lookup("Supersampling") < Lookup("SceneScale"));
    assert(Lookup("Input") < Lookup("Play"));
}
