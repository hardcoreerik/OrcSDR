import React, { useEffect, useMemo, useRef, useState } from 'react';
import type { Ft8Decode, Ft8WorldDataPayload } from '../../types/orcsdr';
import {
  distanceBearing,
  maidenheadCenter,
  maidenheadValid,
} from '../../utils/ft8Geo';

interface Ft8WorldMapCanvasProps {
  world: Ft8WorldDataPayload | null;
  decodes: Ft8Decode[];
  stationKnown: boolean;
  stationLatitude: number;
  stationLongitude: number;
  stationGrid: string;
  labelsOn: boolean;
  highlightedCall: string | null;
  onSelectCall: (callsign: string) => void;
}

interface PlottedStation {
  callsign: string;
  grid: string;
  kind: Ft8Decode['kind'];
  lat: number;
  lon: number;
  snrDb: number;
  distanceKm: number | null;
  bearingDeg: number | null;
}

// Equirectangular projection matching apps/orcsdr-tab5/ui/ft8_world_projection.hpp
function project(lat: number, lon: number, w: number, h: number): [number, number] {
  const clampedLon = lon === 180 ? -180 : lon;
  const x = ((clampedLon + 180) / 360) * w;
  const y = ((90 - lat) / 180) * h;
  return [x, y];
}

// Representative Maidenhead fields shown when LABELS ON is enabled
const FIELD_LABELS: Array<{ label: string; lon: number; lat: number }> = [
  { label: 'BP', lon: -150, lat: 65 },
  { label: 'CN', lon: -130, lat: 45 },
  { label: 'DN', lon: -110, lat: 45 },
  { label: 'EN', lon: -90, lat: 45 },
  { label: 'FN', lon: -70, lat: 45 },
  { label: 'CM', lon: -130, lat: 35 },
  { label: 'EM', lon: -90, lat: 35 },
  { label: 'BL', lon: -150, lat: 25 },
  { label: 'EK', lon: -90, lat: 15 },
  { label: 'GF', lon: -50, lat: -35 },
  { label: 'IO', lon: -10, lat: 55 },
  { label: 'JO', lon: 10, lat: 55 },
  { label: 'JN', lon: 10, lat: 45 },
  { label: 'KO', lon: 30, lat: 55 },
  { label: 'PM', lon: 130, lat: 35 },
  { label: 'QF', lon: 150, lat: -35 },
  { label: 'RE', lon: 170, lat: -45 },
];

export const Ft8WorldMapCanvas: React.FC<Ft8WorldMapCanvasProps> = ({
  world,
  decodes,
  stationKnown,
  stationLatitude,
  stationLongitude,
  stationGrid,
  labelsOn,
  highlightedCall,
  onSelectCall,
}) => {
  const canvasRef = useRef<HTMLCanvasElement | null>(null);
  const [hovered, setHovered] = useState<PlottedStation | null>(null);

  const stations = useMemo<PlottedStation[]>(() => {
    const byCall = new Map<string, PlottedStation>();
    for (const d of decodes) {
      if (!d.callsign || !maidenheadValid(d.grid)) continue;
      const center = maidenheadCenter(d.grid);
      if (!center) continue;
      const geom = stationKnown
        ? distanceBearing(
            { latitude: stationLatitude, longitude: stationLongitude },
            center,
          )
        : null;
      byCall.set(d.callsign, {
        callsign: d.callsign,
        grid: d.grid,
        kind: d.kind,
        lat: center.latitude,
        lon: center.longitude,
        snrDb: d.snr_db,
        distanceKm: geom ? geom.distanceKm : null,
        bearingDeg: geom ? geom.bearingDeg : null,
      });
    }
    return Array.from(byCall.values());
  }, [decodes, stationKnown, stationLatitude, stationLongitude]);

  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    const ctx = canvas.getContext('2d');
    if (!ctx) return;

    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const rect = canvas.getBoundingClientRect();
    const cssW = Math.max(280, Math.floor(rect.width));
    const cssH = Math.max(160, Math.floor(rect.height));

    if (canvas.width !== Math.floor(cssW * dpr) || canvas.height !== Math.floor(cssH * dpr)) {
      canvas.width = Math.floor(cssW * dpr);
      canvas.height = Math.floor(cssH * dpr);
    }

    ctx.save();
    ctx.scale(dpr, dpr);

    // Ocean canvas
    ctx.fillStyle = '#06111c';
    ctx.fillRect(0, 0, cssW, cssH);

    // Subtle polar cap bands beyond Web Mercator +/-85.05 deg (matching ft8_world_projection.hpp)
    const polarBandH = ((90 - 85.0511) / 180) * cssH;
    ctx.fillStyle = 'rgba(20, 38, 54, 0.35)';
    ctx.fillRect(0, 0, cssW, polarBandH);
    ctx.fillRect(0, cssH - polarBandH, cssW, polarBandH);

    // 30 deg lat/lon graticule matching draw_globe() lines 751-760
    ctx.strokeStyle = 'rgba(41, 74, 96, 0.45)';
    ctx.lineWidth = 1;
    for (let lon = -150; lon <= 150; lon += 30) {
      const [x] = project(0, lon, cssW, cssH);
      ctx.beginPath();
      ctx.moveTo(Math.round(x) + 0.5, 0);
      ctx.lineTo(Math.round(x) + 0.5, cssH);
      ctx.stroke();
    }
    for (let lat = -60; lat <= 60; lat += 30) {
      const [, y] = project(lat, 0, cssW, cssH);
      ctx.beginPath();
      ctx.moveTo(0, Math.round(y) + 0.5);
      ctx.lineTo(cssW, Math.round(y) + 0.5);
      ctx.stroke();
    }

    // Actual Natural Earth 1:110m coastlines & country borders from apps/orcsdr-tab5/ui/ft8_world_data.cpp
    if (world && world.segments.length > 0) {
      // Coastlines (kind === 0)
      ctx.fillStyle = 'rgba(19, 44, 62, 0.65)';
      ctx.strokeStyle = '#2d6c8e';
      ctx.lineWidth = 1;
      for (const seg of world.segments) {
        if (seg.kind !== 0 || seg.points.length < 4) continue;
        ctx.beginPath();
        for (let i = 0; i < seg.points.length; i += 2) {
          const [px, py] = project(seg.points[i + 1], seg.points[i], cssW, cssH);
          if (i === 0) {
            ctx.moveTo(px, py);
          } else {
            const [prevX] = project(seg.points[i - 1], seg.points[i - 2], cssW, cssH);
            if (Math.abs(px - prevX) > cssW * 0.5) {
              ctx.moveTo(px, py);
            } else {
              ctx.lineTo(px, py);
            }
          }
        }
        ctx.fill();
        ctx.stroke();
      }

      // Country borders (kind === 1)
      ctx.strokeStyle = 'rgba(45, 108, 142, 0.45)';
      ctx.lineWidth = 0.75;
      for (const seg of world.segments) {
        if (seg.kind !== 1 || seg.points.length < 4) continue;
        ctx.beginPath();
        for (let i = 0; i < seg.points.length; i += 2) {
          const [px, py] = project(seg.points[i + 1], seg.points[i], cssW, cssH);
          if (i === 0) {
            ctx.moveTo(px, py);
          } else {
            const [prevX] = project(seg.points[i - 1], seg.points[i - 2], cssW, cssH);
            if (Math.abs(px - prevX) > cssW * 0.5) {
              ctx.moveTo(px, py);
            } else {
              ctx.lineTo(px, py);
            }
          }
        }
        ctx.stroke();
      }
    }

    // Optional Maidenhead field labels when LABELS ON
    if (labelsOn) {
      ctx.font = '600 10px "JetBrains Mono", monospace';
      ctx.fillStyle = 'rgba(130, 178, 206, 0.52)';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      for (const fl of FIELD_LABELS) {
        const [x, y] = project(fl.lat, fl.lon, cssW, cssH);
        ctx.fillText(fl.label, x, y);
      }
    }

    // Draw subtle great-circle path to hovered or highlighted station
    const focusStation =
      hovered ?? (highlightedCall ? stations.find((s) => s.callsign === highlightedCall) ?? null : null);
    if (stationKnown && focusStation) {
      ctx.strokeStyle = 'rgba(107, 255, 0, 0.65)';
      ctx.lineWidth = 1.5;
      ctx.setLineDash([4, 4]);
      const steps = 32;
      const lat1 = (stationLatitude * Math.PI) / 180;
      const lon1 = (stationLongitude * Math.PI) / 180;
      const lat2 = (focusStation.lat * Math.PI) / 180;
      const lon2 = (focusStation.lon * Math.PI) / 180;
      const d =
        2 *
        Math.asin(
          Math.sqrt(
            Math.sin((lat2 - lat1) / 2) ** 2 +
              Math.cos(lat1) * Math.cos(lat2) * Math.sin((lon2 - lon1) / 2) ** 2,
          ),
        );
      if (d > 0.0001) {
        ctx.beginPath();
        let prevX = -9999;
        for (let s = 0; s <= steps; s++) {
          const f = s / steps;
          const a = Math.sin((1 - f) * d) / Math.sin(d);
          const b = Math.sin(f * d) / Math.sin(d);
          const x = a * Math.cos(lat1) * Math.cos(lon1) + b * Math.cos(lat2) * Math.cos(lon2);
          const y = a * Math.cos(lat1) * Math.sin(lon1) + b * Math.cos(lat2) * Math.sin(lon2);
          const z = a * Math.sin(lat1) + b * Math.sin(lat2);
          const lat = (Math.atan2(z, Math.sqrt(x * x + y * y)) * 180) / Math.PI;
          const lon = (Math.atan2(y, x) * 180) / Math.PI;
          const [px, py] = project(lat, lon, cssW, cssH);
          if (s === 0 || Math.abs(px - prevX) > cssW * 0.5) {
            ctx.moveTo(px, py);
          } else {
            ctx.lineTo(px, py);
          }
          prevX = px;
        }
        ctx.stroke();
      }
      ctx.setLineDash([]);
    }

    // Plot decoded stations (green = CQ, yellow = QSO matching draw_globe() line 769)
    for (const st of stations) {
      const [sx, sy] = project(st.lat, st.lon, cssW, cssH);
      const isFocus =
        hovered?.callsign === st.callsign || highlightedCall === st.callsign;
      const color = st.kind === 'cq' ? '#6bff00' : '#ffe633';
      if (isFocus) {
        ctx.strokeStyle = '#ffffff';
        ctx.lineWidth = 1.5;
        ctx.beginPath();
        ctx.arc(sx, sy, 8, 0, Math.PI * 2);
        ctx.stroke();
      }
      ctx.fillStyle = color;
      ctx.beginPath();
      ctx.arc(sx, sy, isFocus ? 5 : 4, 0, Math.PI * 2);
      ctx.fill();

      if (labelsOn) {
        ctx.font = '600 10px "JetBrains Mono", monospace';
        ctx.fillStyle = isFocus ? '#ffffff' : 'rgba(232, 238, 244, 0.85)';
        ctx.textAlign = 'left';
        ctx.textBaseline = 'middle';
        const labelX = sx > cssW - 68 ? sx - 54 : sx + 7;
        ctx.fillText(st.callsign, labelX, sy - 6);
      }
    }

    // Receiver YOU crosshair marker matching draw_globe() lines 776-781
    if (stationKnown) {
      const [ux, uy] = project(stationLatitude, stationLongitude, cssW, cssH);
      ctx.strokeStyle = '#ffffff';
      ctx.lineWidth = 1.5;
      ctx.beginPath();
      ctx.arc(ux, uy, 7, 0, Math.PI * 2);
      ctx.stroke();
      ctx.beginPath();
      ctx.moveTo(ux - 11, uy);
      ctx.lineTo(ux + 11, uy);
      ctx.moveTo(ux, uy - 11);
      ctx.lineTo(ux, uy + 11);
      ctx.stroke();

      ctx.font = '700 11px "Chakra Petch", sans-serif';
      ctx.fillStyle = '#ffffff';
      ctx.textAlign = 'left';
      ctx.textBaseline = 'middle';
      ctx.fillText(
        stationGrid ? `YOU (${stationGrid})` : 'YOU',
        Math.min(cssW - 76, ux + 12),
        Math.max(12, Math.min(cssH - 12, uy - 11)),
      );
    }

    ctx.restore();
  }, [
    world,
    stations,
    stationKnown,
    stationLatitude,
    stationLongitude,
    stationGrid,
    labelsOn,
    hovered,
    highlightedCall,
  ]);

  const findNearestStation = (clientX: number, clientY: number): PlottedStation | null => {
    const canvas = canvasRef.current;
    if (!canvas) return null;
    const rect = canvas.getBoundingClientRect();
    const mx = clientX - rect.left;
    const my = clientY - rect.top;
    let best: PlottedStation | null = null;
    let bestDist = 18;
    for (const st of stations) {
      const [sx, sy] = project(st.lat, st.lon, rect.width, rect.height);
      const d = Math.hypot(sx - mx, sy - my);
      if (d < bestDist) {
        bestDist = d;
        best = st;
      }
    }
    return best;
  };

  return (
    <div className="relative w-full aspect-[2/1] min-h-[220px] rounded border border-[#00bcff]/25 overflow-hidden bg-[#06111c]">
      <canvas
        ref={canvasRef}
        onPointerMove={(e) => setHovered(findNearestStation(e.clientX, e.clientY))}
        onPointerLeave={() => setHovered(null)}
        onClick={(e) => {
          const hit = findNearestStation(e.clientX, e.clientY);
          if (hit) onSelectCall(hit.callsign);
        }}
        className={`w-full h-full block ${hovered ? 'cursor-pointer' : 'cursor-crosshair'}`}
      />
      {hovered && (
        <div className="pointer-events-none absolute top-2.5 left-2.5 rounded border border-[#00bcff]/45 bg-[#040a12]/92 px-3 py-1.5 text-xs orc-tabular">
          <div className="font-semibold text-[#6bff00]">
            {hovered.callsign} <span className="text-[#29c7ff]">{hovered.grid}</span>
          </div>
          <div className="text-[#a6bccd]">
            {hovered.distanceKm !== null && hovered.bearingDeg !== null
              ? `${Math.round(hovered.distanceKm)} km · ${Math.round(hovered.bearingDeg)}°`
              : 'Set receiver location for distance'}
          </div>
          <div className="text-[10px] text-[#7c96aa]">Click for station history</div>
        </div>
      )}
    </div>
  );
};
