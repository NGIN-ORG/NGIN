#include "Place.hlsli"
Surface main(uint id: SV_VertexID){return Project(id,view[0].rig.y);}
