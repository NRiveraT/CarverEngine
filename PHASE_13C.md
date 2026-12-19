# Imported models and actor editing

## Try the sample

1. Open Window → Assets → Models. Browse to assets/models/Signal.glb and import as Signal at scale 1. The equivalent Signal.gltf needs Signal.bin alongside it.
2. Assign materials to the two slots. Place static mesh creates a level object. Leave its whole-object material override empty to see the slots. Collides controls triangle collision independently of lighting.
3. Save the level and bake after placement or a material change. Static models contribute geometry and diffuse color alongside Carver and CSG. Keep generated mesh and texture caches with the project. Model and material definitions belong to the level.
4. Reimport reads the original file and scale. Replace from Source uses the chosen file and scale. Preserve source material names to keep slot assignments. Save again after checking changes.

This importer handles static glTF 2 triangle meshes with UV0. Flattened node transforms are baked into the model. Avoid skins, compressed geometry, sparse accessors and translucent materials. The static placement budget includes repeated geometry and caps imported placements together at 500,000 triangles and 1.5 million vertices.

## Use a model on an actor

Choose Mesh in the actor viewport and select the model. Drag a component onto its parent in the tree or use Parent in Details. Reparenting keeps local values, so check the resulting pose. A moving mesh reads indirect lighting at runtime. Use a static placement for baked occlusion and triangle collision.

Select a placed instance in the level or outliner. Q selects, W translates, E rotates and R scales. F frames the actor pivot. Double-click to edit the asset shared by instances.

## Drive another actor

Place a target actor and give it a unique name. On a rotation node use Choose on Target for a direct component binding. To share a reference, search for the component reference under Find or cache. Pick the placed actor and component and connect the pink output to the Target inputs. Find by actor name supports lookup by unique enabled instance name and asset type. The runtime caches the result for that instance. Missing or ambiguous external targets do not redirect to self.

Get Rotation reads local degrees. Set Rotation needs an execution wire, for example Begin Play to set the initial pose once. Test cross-actor bindings in the level because the isolated asset preview has no other instances.
