"""An analysis-only optimizer configuration for result API tests."""
from backtesting.batch import MeanReversionJob
from backtesting.optimization import (Optimizer, TrainTestEvaluator, GridSearch,
    GridSearchConfig, ParameterGrid, ObjectiveConfig, OptimizationDirection)
optimizer = Optimizer(
    algorithm=GridSearch(GridSearchConfig(ParameterGrid({}), lambda cid, p: MeanReversionJob(cid))),
    evaluator=TrainTestEvaluator(objective=ObjectiveConfig("total_return", OptimizationDirection.MAXIMIZE)),
)
