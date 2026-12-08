#include "FlowFX/FlowFXGroundLayer.h"

#include <algorithm>
#include <cmath>

namespace FlowFX
{
	float GroundLayer::PreviousField::Sample(const std::vector<float>& field, const glm::vec2& planarPosition) const {
		if (width == 0u || height == 0u || field.empty()) {
			return 0.0f;
		}
		const glm::vec2 local = (planarPosition - origin) / cellSize - glm::vec2(0.5f);
		const glm::vec2 base(std::floor(local.x), std::floor(local.y));
		const glm::vec2 frac = local - base;
		float total = 0.0f;
		for (int dy = 0; dy < 2; ++dy) {
			for (int dx = 0; dx < 2; ++dx) {
				const int cx = static_cast<int>(base.x) + dx;
				const int cy = static_cast<int>(base.y) + dy;
				if (cx < 0 || cy < 0 || cx >= static_cast<int>(width) || cy >= static_cast<int>(height)) {
					continue;
				}
				const float wx = dx ? frac.x : 1.0f - frac.x;
				const float wy = dy ? frac.y : 1.0f - frac.y;
				total += wx * wy * field[static_cast<size_t>(cy) * width + static_cast<size_t>(cx)];
			}
		}
		return total;
	}

	void GroundLayer::Clear() {
		m_Width = 0u;
		m_Height = 0u;
		m_AccumVolume.clear();
		m_AccumExcessMass.clear();
		m_AccumAmbientMass.clear();
		m_Depth.clear();
		m_ReducedGravity.clear();
		m_Head.clear();
		m_Previous = PreviousField{};
	}

	void GroundLayer::BeginAccumulate(const glm::vec2& minBounds, const glm::vec2& maxBounds) {
		// Keep the current field so EndAccumulate can blend against it after the re-fit.
		m_Previous.width = m_Width;
		m_Previous.height = m_Height;
		m_Previous.cellSize = m_CellSize;
		m_Previous.origin = m_Origin;
		m_Previous.depth = m_Depth;
		m_Previous.reducedGravity = m_ReducedGravity;

		// Margin so the gradient at the outermost occupied cell still sees an
		// empty neighbour; otherwise the front stops spreading.
		const float margin = std::max(m_Settings.cellSize, 1e-3f) * 2.0f;
		const glm::vec2 lo = minBounds - glm::vec2(margin);
		const glm::vec2 hi = maxBounds + glm::vec2(margin);
		const glm::vec2 extent = glm::max(hi - lo, glm::vec2(m_Settings.cellSize));

		const uint32_t maxResolution = std::max(m_Settings.maxResolution, 4u);
		m_CellSize = std::max(m_Settings.cellSize, 1e-3f);
		// Coarsen the cells rather than grow past maxResolution.
		const float neededCells = std::max(extent.x, extent.y) / m_CellSize;
		if (neededCells > static_cast<float>(maxResolution)) {
			m_CellSize = std::max(extent.x, extent.y) / static_cast<float>(maxResolution);
		}

		m_Width = std::min(maxResolution, static_cast<uint32_t>(std::ceil(extent.x / m_CellSize)) + 1u);
		m_Height = std::min(maxResolution, static_cast<uint32_t>(std::ceil(extent.y / m_CellSize)) + 1u);
		m_Origin = lo;

		const size_t cellCount = static_cast<size_t>(m_Width) * static_cast<size_t>(m_Height);
		m_AccumVolume.assign(cellCount, 0.0f);
		m_AccumExcessMass.assign(cellCount, 0.0f);
		m_AccumAmbientMass.assign(cellCount, 0.0f);
	}

	void GroundLayer::Splat(const glm::vec2& planarPosition, const float volume, const float excessDensity,
		const float ambientDensity) {
		if (IsEmpty() || volume <= 0.0f) {
			return;
		}
		// Bilinear splat; nearest-cell gives a stepped field and jerky gradients.
		const glm::vec2 local = (planarPosition - m_Origin) / m_CellSize - glm::vec2(0.5f);
		const glm::vec2 base(std::floor(local.x), std::floor(local.y));
		const glm::vec2 frac = local - base;
		for (int dy = 0; dy < 2; ++dy) {
			for (int dx = 0; dx < 2; ++dx) {
				const glm::ivec2 cell(static_cast<int>(base.x) + dx, static_cast<int>(base.y) + dy);
				if (!InBounds(cell)) {
					continue;
				}
				const float wx = dx ? frac.x : 1.0f - frac.x;
				const float wy = dy ? frac.y : 1.0f - frac.y;
				const float weight = wx * wy;
				const size_t index = CellIndex(cell);
				m_AccumVolume[index] += volume * weight;
				m_AccumExcessMass[index] += volume * weight * excessDensity;
				m_AccumAmbientMass[index] += volume * weight * ambientDensity;
			}
		}
	}

	void GroundLayer::EndAccumulate(const float deltaTime) {
		if (IsEmpty()) {
			m_Depth.clear();
			m_ReducedGravity.clear();
			m_Head.clear();
			return;
		}
		const size_t cellCount = static_cast<size_t>(m_Width) * static_cast<size_t>(m_Height);
		m_Depth.assign(cellCount, 0.0f);
		m_ReducedGravity.assign(cellCount, 0.0f);
		m_Head.assign(cellCount, 0.0f);

		const float cellArea = m_CellSize * m_CellSize;
		// Exponential smoothing toward the freshly splatted field.
		const float tau = std::max(m_Settings.smoothingTime, 1e-4f);
		const float blend = deltaTime > 0.0f ? 1.0f - std::exp(-deltaTime / tau) : 1.0f;

		for (uint32_t y = 0; y < m_Height; ++y) {
			for (uint32_t x = 0; x < m_Width; ++x) {
				const size_t index = static_cast<size_t>(y) * m_Width + static_cast<size_t>(x);
				const float volume = m_AccumVolume[index];
				const float targetDepth = volume / cellArea;

				// Volume-weighted g' = g * (rho_layer - rho_air) / rho_air.
				// Negative where the parcels have become buoyant.
				float targetReducedGravity = 0.0f;
				if (volume > 1e-9f) {
					const float meanExcess = m_AccumExcessMass[index] / volume;
					const float meanAmbient = std::max(m_AccumAmbientMass[index] / volume, 1e-4f);
					targetReducedGravity = kGravity * meanExcess / meanAmbient;
				}

				const glm::vec2 worldPosition = m_Origin + (glm::vec2(static_cast<float>(x), static_cast<float>(y)) + glm::vec2(0.5f)) * m_CellSize;
				const float previousDepth = m_Previous.Sample(m_Previous.depth, worldPosition);
				const float previousReducedGravity = m_Previous.Sample(m_Previous.reducedGravity, worldPosition);

				const float depth = previousDepth + (targetDepth - previousDepth) * blend;
				const float reducedGravity = previousReducedGravity + (targetReducedGravity - previousReducedGravity) * blend;

				m_Depth[index] = depth < m_Settings.minimumDepth ? 0.0f : depth;
				m_ReducedGravity[index] = reducedGravity;
				// Only heavy cells drive spreading; buoyant cells are left to the buoyancy module.
				m_Head[index] = std::max(reducedGravity, 0.0f) * m_Depth[index];
			}
		}
	}

	float GroundLayer::SampleBilinear(const std::vector<float>& field, const glm::vec2& planarPosition) const {
		if (IsEmpty() || field.empty()) {
			return 0.0f;
		}
		const glm::vec2 local = (planarPosition - m_Origin) / m_CellSize - glm::vec2(0.5f);
		const glm::vec2 base(std::floor(local.x), std::floor(local.y));
		const glm::vec2 frac = local - base;
		float total = 0.0f;
		for (int dy = 0; dy < 2; ++dy) {
			for (int dx = 0; dx < 2; ++dx) {
				const glm::ivec2 cell(static_cast<int>(base.x) + dx, static_cast<int>(base.y) + dy);
				if (!InBounds(cell)) {
					continue;
				}
				const float wx = dx ? frac.x : 1.0f - frac.x;
				const float wy = dy ? frac.y : 1.0f - frac.y;
				total += wx * wy * field[CellIndex(cell)];
			}
		}
		return total;
	}

	float GroundLayer::SampleDepth(const glm::vec2& planarPosition) const {
		return SampleBilinear(m_Depth, planarPosition);
	}

	float GroundLayer::SampleReducedGravity(const glm::vec2& planarPosition) const {
		return SampleBilinear(m_ReducedGravity, planarPosition);
	}

	glm::vec2 GroundLayer::SampleSlumpAcceleration(const glm::vec2& planarPosition) const {
		if (IsEmpty() || m_Head.empty()) {
			return glm::vec2(0.0f);
		}
		// dU/dt = -grad(g'h), central difference one cell either side.
		const float h = m_CellSize;
		const float headXPlus = SampleBilinear(m_Head, planarPosition + glm::vec2(h, 0.0f));
		const float headXMinus = SampleBilinear(m_Head, planarPosition - glm::vec2(h, 0.0f));
		const float headYPlus = SampleBilinear(m_Head, planarPosition + glm::vec2(0.0f, h));
		const float headYMinus = SampleBilinear(m_Head, planarPosition - glm::vec2(0.0f, h));
		return glm::vec2(
			-(headXPlus - headXMinus) / (2.0f * h),
			-(headYPlus - headYMinus) / (2.0f * h));
	}

	float GroundLayer::SampleFrontSpeed(const glm::vec2& planarPosition) const {
		const float head = SampleBilinear(m_Head, planarPosition);
		if (head <= 0.0f) {
			return 0.0f;
		}
		return std::max(m_Settings.frontFroudeNumber, 0.0f) * std::sqrt(head);
	}

	float GroundLayer::SampleLayerDensity(const glm::vec2& planarPosition, const float ambientDensity) const {
		if (IsEmpty()) {
			return ambientDensity;
		}
		const float reducedGravity = SampleBilinear(m_ReducedGravity, planarPosition);
		return std::max(ambientDensity * (1.0f + reducedGravity / kGravity), 1e-4f);
	}

	float GroundLayer::TotalVolume() const {
		if (IsEmpty()) {
			return 0.0f;
		}
		const float cellArea = m_CellSize * m_CellSize;
		float total = 0.0f;
		for (const float depth : m_Depth) {
			total += depth * cellArea;
		}
		return total;
	}
}
