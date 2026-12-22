#pragma once

struct FUSIONHUD_Provider;

namespace vehicles::fleet {
void Attach(FUSIONHUD_Provider& provider);
void Revert();
}
