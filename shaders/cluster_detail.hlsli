#ifndef CARVER_CLUSTER_DETAIL
#define CARVER_CLUSTER_DETAIL
// The low three bits report the selected geometry. Higher bits can
// hold a remap slot. Ordinary multi-draw parents share the first code.
uint ClusterParentLevel(bool upper) {
  return upper ? 4u : 2u;
}
bool ClusterIsParent(uint detail) {
  uint level=detail&7u;
  return level==ClusterParentLevel(false) || level==ClusterParentLevel(true);
}
#endif
