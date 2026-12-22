// Removed in v1.8.1: the group opacity table.
//
// Measured on WHAT: 99.5% of lookups came from the table, but there were only
// about 1,900 lookups per frame, while hooking GameObject::groupOpacityMod
// added overhead to 100,000+ calls per frame. Visibility got slower
// (e.g. 0.80 -> 1.23 ms per frame at 60-70%), so the feature was taken out.
// This file is intentionally empty.
