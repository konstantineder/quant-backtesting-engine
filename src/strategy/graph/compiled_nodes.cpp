#include "strategy/graph/compiled_nodes.hpp"

indicators::Lag CompiledLagNode::createState() const { return indicators::Lag{periods}; }
indicators::SMA CompiledSMANode::createState() const { return indicators::SMA{window}; }
indicators::RollingStd CompiledRollingStdNode::createState() const {
    return indicators::RollingStd{window, ddof};
}
