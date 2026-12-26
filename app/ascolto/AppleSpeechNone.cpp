#include "AppleSpeech.h"
// other systems, or a Mac whose tools cannot build AppleSpeech.mm
struct AppleSpeech::Impl {};
AppleSpeech::AppleSpeech() = default;
AppleSpeech::~AppleSpeech() = default;
bool AppleSpeech::compiledIn() { return false; }
void AppleSpeech::askPermission (std::function<void()> done) { if (done) done(); }
std::string AppleSpeech::problem() const { return "solo su Mac"; }
std::string AppleSpeech::transcribe (const std::vector<float>&, const std::vector<std::string>&) { return {}; }
