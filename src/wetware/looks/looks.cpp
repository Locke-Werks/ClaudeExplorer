#include "looks/looks.h"

namespace cx::wet {

std::span<const Look* const> looks()
{
    // The order of the menu.
    static const Look* const all[] = {
#ifdef WET_LOOK_cortex
        &kCortex,
#endif
#ifdef WET_LOOK_substrate
        &kSubstrate,
#endif
#ifdef WET_LOOK_orrery
        &kOrrery,
#endif
#ifdef WET_LOOK_cerebrum
        &kCerebrum,
#endif
#ifdef WET_LOOK_arcology
        &kArcology,
#endif
#ifdef WET_LOOK_slipstream
        &kSlipstream,
#endif
#ifdef WET_LOOK_ridgeline
        &kRidgeline,
#endif
#ifdef WET_LOOK_abyss
        &kAbyss,
#endif
#ifdef WET_LOOK_classic
        &kClassic,
#endif
#ifdef WET_LOOK_datum
        &kDatum,
#endif
#ifdef WET_LOOK_kiln
        &kKiln,
#endif
#ifdef WET_LOOK_quipu
        &kQuipu,
#endif
#ifdef WET_LOOK_intaglio
        &kIntaglio,
#endif
#ifdef WET_LOOK_firn
        &kFirn,
#endif
#ifdef WET_LOOK_meniscus
        &kMeniscus,
#endif
#ifdef WET_LOOK_counterpoise
        &kCounterpoise,
#endif
#ifdef WET_LOOK_catalogue
        &kCatalogue,
#endif
#ifdef WET_LOOK_telex
        &kTelex,
#endif
    };
    return all;
}

const Look* findLook(std::string_view id)
{
    for (const Look* l : looks())
        if (id == l->id)
            return l;
    return nullptr;
}

} // namespace cx::wet
