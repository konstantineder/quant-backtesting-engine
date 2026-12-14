#include "strategy/graph/compiled_nodes.hpp"

indicators::Lag CompiledLagNode::createState() const { return indicators::Lag{periods}; }
indicators::SMA CompiledSMANode::createState() const { return indicators::SMA{window}; }
indicators::EMA CompiledEMANode::createState() const { return indicators::EMA(period, smoothing_factor); }
indicators::RollingStd CompiledRollingStdNode::createState() const {
    return indicators::RollingStd{window, ddof};
}
