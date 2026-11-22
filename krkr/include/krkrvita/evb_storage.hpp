#pragma once

namespace TJS { class tTJSString; }
class iTVPStorageLister;

namespace krkrvita {

void mount_evb_storage(const TJS::tTJSString& directory);
TJS::tTJSString evb_placed_path(const TJS::tTJSString& normalized);
void list_evb_storage(const TJS::tTJSString& directory, iTVPStorageLister* lister);

} // namespace krkrvita
