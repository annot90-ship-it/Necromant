import * as THREE from 'three';
import { GLTFExporter } from 'three/examples/jsm/exporters/GLTFExporter.js';
import {
  buildWingedLionRig,
  disposeWingedLionRig,
  updateWingedLionAnimation,
  WingedLionAnimMode,
} from './wingedLionBuilder';

/**
 * Expands InstancedMesh children into plain THREE.Mesh nodes so Blender, Godot,
 * Unity, and Windows 3D Viewer all preserve every rivet and repeated detail.
 */
function expandInstancedMeshes(root: THREE.Object3D) {
  const toReplace: THREE.InstancedMesh[] = [];
  root.traverse((obj) => {
    if ((obj as THREE.InstancedMesh).isInstancedMesh) {
      toReplace.push(obj as THREE.InstancedMesh);
    }
  });

  const tmpMat = new THREE.Matrix4();
  for (const inst of toReplace) {
    const parent = inst.parent;
    if (!parent) continue;

    const group = new THREE.Group();
    group.name = `${inst.name || 'Instanced'}_Expanded`;
    group.position.copy(inst.position);
    group.quaternion.copy(inst.quaternion);
    group.scale.copy(inst.scale);

    for (let i = 0; i < inst.count; i++) {
      inst.getMatrixAt(i, tmpMat);
      const mesh = new THREE.Mesh(inst.geometry, inst.material);
      mesh.applyMatrix4(tmpMat);
      mesh.castShadow = inst.castShadow;
      mesh.receiveShadow = inst.receiveShadow;
      group.add(mesh);
    }

    parent.add(group);
    parent.remove(inst);
  }
}

/**
 * Exports a clean standalone Winged_Lion.glb binary with all procedural fur,
 * mane, feather alpha cutouts, leather, and lion medallion textures embedded.
 */
export async function exportWingedLionGlb(
  mode: WingedLionAnimMode = 'Idle_Spread'
): Promise<number> {
  const exportMode: WingedLionAnimMode =
    mode === 'Summon' || mode === 'Dismiss' ? 'Idle_Spread' : mode;

  const rig = buildWingedLionRig(false);
  try {
    // Advance slightly so lerped wing/leg joints settle into the selected pose
    const steps = exportMode === 'Idle_Spread' ? 1 : 24;
    for (let i = 0; i < steps; i++) {
      updateWingedLionAnimation(rig, exportMode, exportMode === 'Idle_Spread' ? 0.016 : 0.05);
    }
    rig.root.scale.setScalar(1);
    rig.root.position.set(0, 0, 0);
    rig.root.rotation.set(0, 0, 0);
    rig.root.updateMatrixWorld(true);

    expandInstancedMeshes(rig.root);

    const exporter = new GLTFExporter();
    const result = await exporter.parseAsync(rig.root, {
      binary: true,
      embedImages: true,
      onlyVisible: true,
    });

    if (!(result instanceof ArrayBuffer)) {
      throw new Error('Expected binary GLB ArrayBuffer');
    }

    const blob = new Blob([result], { type: 'model/gltf-binary' });
    const url = URL.createObjectURL(blob);
    const link = document.createElement('a');
    link.href = url;
    link.download = 'Winged_Lion.glb';
    document.body.appendChild(link);
    link.click();
    document.body.removeChild(link);
    window.setTimeout(() => URL.revokeObjectURL(url), 4000);

    return result.byteLength;
  } finally {
    disposeWingedLionRig(rig);
  }
}
