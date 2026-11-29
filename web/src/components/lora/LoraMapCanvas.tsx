import React, { useCallback, useEffect, useRef } from 'react';
import { Minus, Plus } from 'lucide-react';
import type { Ft8WorldDataPayload, LoraNode } from '../../types/orcsdr';

interface LoraMapCanvasProps {
  nodes: LoraNode[];
  selectedNodeId: number;
  centerLat: number;
  centerLon: number;
  zoom: number;
  labelsEnabled: boolean;
  receiverValid: boolean;
  receiverLat: number;
  receiverLon: number;
  worldData: Ft8WorldDataPayload | null;
  onPan: (nextLat: number, nextLon: number) => void;
  onZoomChange: (nextZoom: number) => void;
  onSelectNode: (nodeId: number) => void;
}

const TILE_SIZE = 256;

// Subtle local Eugene / Willamette Valley river reference curve (for regional zoom 10-15 offline clarity)
const WILLAMETTE_RIVER_SIM: Array<[number, number]> = [
  [-123.025, 43.99],
  [-123.052, 44.018],
  [-123.071, 44.038],
  [-123.084, 44.056],
  [-123.099, 44.072],
  [-123.112, 44.095],
  [-123.136, 44.122],
  [-123.152, 44.148],
];

function clampLat(lat: number): number {
  return Math.max(-85, Math.min(85, lat));
}

function wrapLon(lon: number): number {
  let x = lon;
  while (x > 180) x -= 360;
  while (x < -180) x += 360;
  return x;
}

function latLonToWorldPx(lat: number, lon: number, zoom: number): { x: number; y: number } {
  const scale = TILE_SIZE * Math.pow(2, zoom);
  const x = ((lon + 180) / 360) * scale;
  const rad = (clampLat(lat) * Math.PI) / 180;
  const sin = Math.sin(rad);
  const y = (0.5 - Math.log((1 + sin) / (1 - sin)) / (4 * Math.PI)) * scale;
  return { x, y };
}

function worldPxToLatLon(wx: number, wy: number, zoom: number): { lat: number; lon: number } {
  const scale = TILE_SIZE * Math.pow(2, zoom);
  const lon = wrapLon((wx / scale) * 360 - 180);
  const n = Math.PI - (2 * Math.PI * wy) / scale;
  const lat = clampLat((180 / Math.PI) * Math.atan(0.5 * (Math.exp(n) - Math.exp(-n))));
  return { lat, lon };
}

function metersPerPixel(lat: number, zoom: number): number {
  return (156543.03392 * Math.cos((lat * Math.PI) / 180)) / Math.pow(2, zoom);
}

function pickNiceScaleMeters(targetMeters: number): { meters: number; label: string } {
  const steps = [
    100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000, 100000, 200000, 500000, 1000000,
    2000000,
  ];
  let best = steps[0];
  for (const s of steps) {
    if (s <= targetMeters * 1.25) best = s;
  }
  return {
    meters: best,
    label: best >= 1000 ? `${best / 1000} km` : `${best} m`,
  };
}

interface PlottedPin {
  id: number;
  x: number;
  y: number;
}

export const LoraMapCanvas: React.FC<LoraMapCanvasProps> = ({
  nodes,
  selectedNodeId,
  centerLat,
  centerLon,
  zoom,
  labelsEnabled,
  receiverValid,
  receiverLat,
  receiverLon,
  worldData,
  onPan,
  onZoomChange,
  onSelectNode,
}) => {
  const containerRef = useRef<HTMLDivElement | null>(null);
  const canvasRef = useRef<HTMLCanvasElement | null>(null);
  const pinsRef = useRef<PlottedPin[]>([]);
  const dragRef = useRef<{
    active: boolean;
    moved: boolean;
    startX: number;
    startY: number;
    startCenterWx: number;
    startCenterWy: number;
  }>({
    active: false,
    moved: false,
    startX: 0,
    startY: 0,
    startCenterWx: 0,
    startCenterWy: 0,
  });

  const renderMap = useCallback(() => {
    const container = containerRef.current;
    const canvas = canvasRef.current;
    if (!container || !canvas) return;

    const rect = container.getBoundingClientRect();
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const w = Math.max(240, Math.floor(rect.width));
    const h = Math.max(220, Math.floor(rect.height));

    if (canvas.width !== Math.floor(w * dpr) || canvas.height !== Math.floor(h * dpr)) {
      canvas.width = Math.floor(w * dpr);
      canvas.height = Math.floor(h * dpr);
    }

    const ctx = canvas.getContext('2d');
    if (!ctx) return;

    ctx.save();
    ctx.scale(dpr, dpr);

    // Tactical dark background (inspired by lora_map_command_center_1152x470.jpg)
    ctx.fillStyle = '#050b13';
    ctx.fillRect(0, 0, w, h);

    const centerWorld = latLonToWorldPx(centerLat, centerLon, zoom);
    const project = (lat: number, lon: number) => {
      const p = latLonToWorldPx(lat, lon, zoom);
      return {
        x: w / 2 + (p.x - centerWorld.x),
        y: h / 2 + (p.y - centerWorld.y),
      };
    };

    // Subtle tactical grid
    const gridSpacing = 56;
    ctx.strokeStyle = 'rgba(41, 199, 255, 0.08)';
    ctx.lineWidth = 1;
    for (let gx = (w / 2) % gridSpacing; gx < w; gx += gridSpacing) {
      ctx.beginPath();
      ctx.moveTo(Math.round(gx) + 0.5, 0);
      ctx.lineTo(Math.round(gx) + 0.5, h);
      ctx.stroke();
    }
    for (let gy = (h / 2) % gridSpacing; gy < h; gy += gridSpacing) {
      ctx.beginPath();
      ctx.moveTo(0, Math.round(gy) + 0.5);
      ctx.lineTo(w, Math.round(gy) + 0.5);
      ctx.stroke();
    }

    // Natural Earth 1:110m vector coastlines & borders (from ft8_world_data.cpp via /api/preview/ft8/world)
    if (worldData && worldData.segments.length > 0) {
      for (const seg of worldData.segments) {
        const pts = seg.points;
        if (pts.length < 4) continue;
        ctx.beginPath();
        let drew = false;
        let prevX = 0;
        for (let i = 0; i < pts.length; i += 2) {
          const lon = pts[i];
          const lat = pts[i + 1];
          const p = project(lat, lon);
          if (i === 0 || Math.abs(p.x - prevX) > w * 0.75) {
            ctx.moveTo(p.x, p.y);
          } else {
            ctx.lineTo(p.x, p.y);
            drew = true;
          }
          prevX = p.x;
        }
        if (drew) {
          ctx.strokeStyle =
            seg.kind === 0 ? 'rgba(41, 199, 255, 0.34)' : 'rgba(143, 166, 184, 0.16)';
          ctx.lineWidth = seg.kind === 0 ? 1.2 : 0.8;
          ctx.stroke();
        }
      }
    }

    // Regional reference waterway at local zoom (offline vector hint around simulated Eugene basin)
    if (zoom >= 9) {
      ctx.beginPath();
      WILLAMETTE_RIVER_SIM.forEach(([lon, lat], idx) => {
        const p = project(lat, lon);
        if (idx === 0) ctx.moveTo(p.x, p.y);
        else ctx.lineTo(p.x, p.y);
      });
      ctx.strokeStyle = 'rgba(41, 199, 255, 0.24)';
      ctx.lineWidth = Math.max(1.5, (zoom - 8) * 0.7);
      ctx.stroke();
    }

    // Range rings centered on Receiver location (1 km, 3 km, 6 km, 12 km)
    const mpp = metersPerPixel(centerLat, zoom);
    if (receiverValid) {
      const rxPos = project(receiverLat, receiverLon);
      const ringMeters = zoom >= 11 ? [1000, 3000, 6000, 12000] : [25000, 75000, 150000];
      ctx.save();
      ctx.setLineDash([3, 4]);
      ctx.strokeStyle = 'rgba(107, 255, 0, 0.16)';
      ctx.lineWidth = 1;
      ctx.font = '10px "JetBrains Mono", ui-monospace, monospace';
      ctx.fillStyle = 'rgba(143, 166, 184, 0.65)';
      ctx.textAlign = 'left';
      for (const rm of ringMeters) {
        const radiusPx = rm / mpp;
        if (radiusPx < 16 || radiusPx > Math.max(w, h) * 1.4) continue;
        ctx.beginPath();
        ctx.arc(rxPos.x, rxPos.y, radiusPx, 0, Math.PI * 2);
        ctx.stroke();
        const lbl = rm >= 1000 ? `${rm / 1000} km` : `${rm} m`;
        ctx.fillText(lbl, rxPos.x + 4, rxPos.y - radiusPx + 10);
      }
      ctx.restore();
    }

    // Center tactical crosshair (matching lora_map_command_center_1152x470.jpg)
    ctx.strokeStyle = 'rgba(41, 199, 255, 0.25)';
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(w / 2 - 12, h / 2);
    ctx.lineTo(w / 2 + 12, h / 2);
    ctx.moveTo(w / 2, h / 2 - 12);
    ctx.lineTo(w / 2, h / 2 + 12);
    ctx.stroke();

    // Label collision tracking (mirrors lora_dashboard.cpp:740-750)
    const labelBoxes: Array<{ x: number; y: number; w: number; h: number }> = [];
    const canPlaceLabel = (x: number, y: number, lw: number, lh: number): boolean => {
      if (x < 6 || y < 6 || x + lw > w - 6 || y + lh > h - 28) return false;
      for (const b of labelBoxes) {
        if (!(x + lw + 4 < b.x || x > b.x + b.w + 4 || y + lh + 2 < b.y || y > b.y + b.h + 2)) {
          return false;
        }
      }
      labelBoxes.push({ x, y, w: lw, h: lh });
      return true;
    };

    // Plot Receiver RX marker (yellow circle + RX label, lora_dashboard.cpp:757-765)
    if (receiverValid) {
      const rx = project(receiverLat, receiverLon);
      if (rx.x >= -12 && rx.x <= w + 12 && rx.y >= -12 && rx.y <= h + 12) {
        ctx.beginPath();
        ctx.arc(rx.x, rx.y, 9, 0, Math.PI * 2);
        ctx.strokeStyle = 'rgba(255, 198, 56, 0.55)';
        ctx.lineWidth = 1.5;
        ctx.stroke();

        ctx.beginPath();
        ctx.arc(rx.x, rx.y, 4.5, 0, Math.PI * 2);
        ctx.fillStyle = '#ffc638';
        ctx.fill();

        ctx.font = 'bold 11px "JetBrains Mono", ui-monospace, monospace';
        ctx.fillStyle = '#ffc638';
        ctx.textAlign = 'left';
        ctx.textBaseline = 'middle';
        if (canPlaceLabel(rx.x + 11, rx.y - 7, 24, 14)) {
          ctx.fillText('RX', rx.x + 11, rx.y);
        }
      }
    }

    // Plot VERIFIED-POSITION nodes ONLY (lora_dashboard.cpp:766-795)
    const nextPins: PlottedPin[] = [];
    // Draw unselected nodes first, selected node on top
    const orderedNodes = [...nodes]
      .filter((n) => n.has_position)
      .sort((a, b) => (a.id === selectedNodeId ? 1 : b.id === selectedNodeId ? -1 : 0));

    for (const node of orderedNodes) {
      const p = project(node.latitude, node.longitude);
      if (p.x < -16 || p.x > w + 16 || p.y < -16 || p.y > h + 16) continue;

      const isSelected = node.id === selectedNodeId;
      nextPins.push({ id: node.id, x: p.x, y: p.y });

      // Line from RX to selected node for quick visual azimuth/range read
      if (isSelected && receiverValid) {
        const rx = project(receiverLat, receiverLon);
        ctx.save();
        ctx.setLineDash([4, 4]);
        ctx.strokeStyle = 'rgba(107, 255, 0, 0.45)';
        ctx.lineWidth = 1.2;
        ctx.beginPath();
        ctx.moveTo(rx.x, rx.y);
        ctx.lineTo(p.x, p.y);
        ctx.stroke();
        ctx.restore();
      }

      // Outer ring
      ctx.beginPath();
      ctx.arc(p.x, p.y, isSelected ? 10 : 7.5, 0, Math.PI * 2);
      ctx.strokeStyle = isSelected ? '#6bff00' : '#29c7ff';
      ctx.lineWidth = isSelected ? 2 : 1.5;
      ctx.stroke();

      // Inner core
      ctx.beginPath();
      ctx.arc(p.x, p.y, isSelected ? 4.5 : 3.5, 0, Math.PI * 2);
      ctx.fillStyle = isSelected ? '#6bff00' : node.from_history ? '#8fa6b8' : '#29c7ff';
      ctx.fill();

      if (labelsEnabled || isSelected) {
        const tag = `${node.favorite ? '★ ' : ''}${node.name}`;
        ctx.font = isSelected
          ? 'bold 11px "JetBrains Mono", ui-monospace, monospace'
          : '11px "JetBrains Mono", ui-monospace, monospace';
        const metrics = ctx.measureText(tag);
        const lw = Math.ceil(metrics.width) + 10;
        const lh = 18;
        const lx = p.x + 12;
        const ly = p.y - lh / 2;

        if (isSelected || canPlaceLabel(lx, ly, lw, lh)) {
          ctx.fillStyle = 'rgba(4, 9, 17, 0.88)';
          ctx.fillRect(lx, ly, lw, lh);
          ctx.strokeStyle = isSelected ? 'rgba(107, 255, 0, 0.7)' : 'rgba(41, 199, 255, 0.35)';
          ctx.lineWidth = 1;
          ctx.strokeRect(lx + 0.5, ly + 0.5, lw - 1, lh - 1);
          ctx.fillStyle = isSelected ? '#6bff00' : '#e8eef4';
          ctx.textAlign = 'left';
          ctx.textBaseline = 'middle';
          ctx.fillText(tag, lx + 5, p.y + 0.5);
        }
      }
    }
    pinsRef.current = nextPins;

    // Compass North indicator (top-left)
    ctx.save();
    ctx.fillStyle = 'rgba(4, 9, 17, 0.82)';
    ctx.fillRect(10, 10, 28, 36);
    ctx.strokeStyle = 'rgba(41, 199, 255, 0.32)';
    ctx.strokeRect(10.5, 10.5, 27, 35);
    ctx.fillStyle = '#e8eef4';
    ctx.font = 'bold 11px "JetBrains Mono", ui-monospace, monospace';
    ctx.textAlign = 'center';
    ctx.textBaseline = 'top';
    ctx.fillText('N', 24, 14);
    ctx.fillStyle = '#6bff00';
    ctx.beginPath();
    ctx.moveTo(24, 27);
    ctx.lineTo(19, 39);
    ctx.lineTo(24, 36);
    ctx.lineTo(29, 39);
    ctx.closePath();
    ctx.fill();
    ctx.restore();

    // Dynamic metric scale bar (bottom-left)
    const scaleChoice = pickNiceScaleMeters(mpp * 92);
    const barPx = Math.max(28, Math.min(130, Math.round(scaleChoice.meters / mpp)));
    ctx.save();
    ctx.fillStyle = 'rgba(4, 9, 17, 0.82)';
    ctx.fillRect(10, h - 32, barPx + 18, 22);
    ctx.strokeStyle = 'rgba(41, 199, 255, 0.25)';
    ctx.strokeRect(10.5, h - 31.5, barPx + 17, 21);
    ctx.strokeStyle = '#e8eef4';
    ctx.lineWidth = 1.5;
    ctx.beginPath();
    ctx.moveTo(18, h - 16);
    ctx.lineTo(18 + barPx, h - 16);
    ctx.moveTo(18, h - 20);
    ctx.lineTo(18, h - 14);
    ctx.moveTo(18 + barPx, h - 20);
    ctx.lineTo(18 + barPx, h - 14);
    ctx.stroke();
    ctx.fillStyle = '#e8eef4';
    ctx.font = '10px "JetBrains Mono", ui-monospace, monospace';
    ctx.textAlign = 'center';
    ctx.textBaseline = 'bottom';
    ctx.fillText(scaleChoice.label, 18 + barPx / 2, h - 19);
    ctx.restore();

    ctx.restore();
  }, [
    nodes,
    selectedNodeId,
    centerLat,
    centerLon,
    zoom,
    labelsEnabled,
    receiverValid,
    receiverLat,
    receiverLon,
    worldData,
  ]);

  useEffect(() => {
    renderMap();
    const container = containerRef.current;
    if (!container) return;
    const ro = new ResizeObserver(() => renderMap());
    ro.observe(container);
    return () => ro.disconnect();
  }, [renderMap]);

  const handlePointerDown = (e: React.PointerEvent<HTMLCanvasElement>) => {
    const center = latLonToWorldPx(centerLat, centerLon, zoom);
    dragRef.current = {
      active: true,
      moved: false,
      startX: e.clientX,
      startY: e.clientY,
      startCenterWx: center.x,
      startCenterWy: center.y,
    };
    e.currentTarget.setPointerCapture(e.pointerId);
  };

  const handlePointerMove = (e: React.PointerEvent<HTMLCanvasElement>) => {
    if (!dragRef.current.active) return;
    const dx = e.clientX - dragRef.current.startX;
    const dy = e.clientY - dragRef.current.startY;
    if (Math.abs(dx) > 4 || Math.abs(dy) > 4) {
      dragRef.current.moved = true;
    }
    if (!dragRef.current.moved) return;
    const next = worldPxToLatLon(
      dragRef.current.startCenterWx - dx,
      dragRef.current.startCenterWy - dy,
      zoom,
    );
    onPan(next.lat, next.lon);
  };

  const handlePointerUp = (e: React.PointerEvent<HTMLCanvasElement>) => {
    if (!dragRef.current.active) return;
    const wasMoved = dragRef.current.moved;
    dragRef.current.active = false;
    try {
      e.currentTarget.releasePointerCapture(e.pointerId);
    } catch {
      // ignore if capture already released
    }

    if (!wasMoved) {
      const rect = e.currentTarget.getBoundingClientRect();
      const px = e.clientX - rect.left;
      const py = e.clientY - rect.top;
      let nearestId: number | null = null;
      let bestDist = 20;
      for (const pin of pinsRef.current) {
        const d = Math.hypot(pin.x - px, pin.y - py);
        if (d < bestDist) {
          bestDist = d;
          nearestId = pin.id;
        }
      }
      if (nearestId !== null) {
        onSelectNode(nearestId);
      }
    }
  };

  const handleWheel = (e: React.WheelEvent<HTMLCanvasElement>) => {
    e.preventDefault();
    const delta = e.deltaY < 0 ? 1 : -1;
    const nextZoom = Math.max(0, Math.min(16, zoom + delta));
    if (nextZoom !== zoom) {
      onZoomChange(nextZoom);
    }
  };

  return (
    <div
      ref={containerRef}
      className="relative h-[300px] w-full overflow-hidden rounded-sm border border-[#29c7ff]/25 bg-[#050b13] sm:h-[360px] lg:h-[420px]"
    >
      <canvas
        ref={canvasRef}
        onPointerDown={handlePointerDown}
        onPointerMove={handlePointerMove}
        onPointerUp={handlePointerUp}
        onWheel={handleWheel}
        className="block h-full w-full cursor-grab touch-none active:cursor-grabbing"
        aria-label="Interactive LoRa verified node geographic map"
      />

      {/* Zoom +/- controls matching Tab5 map touch controls */}
      <div className="absolute right-2.5 top-2.5 flex flex-col gap-1.5">
        <button
          type="button"
          onClick={() => onZoomChange(Math.min(16, zoom + 1))}
          disabled={zoom >= 16}
          aria-label="Zoom map in"
          className="flex h-10 w-10 items-center justify-center rounded-sm border border-[#29c7ff]/40 bg-[#07111c]/90 text-[#e8eef4] transition hover:border-[#6bff00] hover:text-[#6bff00] disabled:opacity-40"
        >
          <Plus className="h-4 w-4" />
        </button>
        <button
          type="button"
          onClick={() => onZoomChange(Math.max(0, zoom - 1))}
          disabled={zoom <= 0}
          aria-label="Zoom map out"
          className="flex h-10 w-10 items-center justify-center rounded-sm border border-[#29c7ff]/40 bg-[#07111c]/90 text-[#e8eef4] transition hover:border-[#6bff00] hover:text-[#6bff00] disabled:opacity-40"
        >
          <Minus className="h-4 w-4" />
        </button>
      </div>

      <div className="pointer-events-none absolute bottom-2.5 right-2.5 rounded-sm border border-[#29c7ff]/20 bg-[#040911]/85 px-2 py-1 text-[10px] tracking-wide text-[#8fa6b8] orc-tabular">
        ZOOM {zoom} · DRAG TO PAN · CLICK PIN TO SELECT
      </div>
    </div>
  );
};
