// Link-time placeholder only. At packaging time this file is replaced by
// the user's original game library with its SONAME changed to libnba_orig.so.
__attribute__((visibility("default")))
int pot_mod_original_dependency_link_anchor(void) { return 0; }
