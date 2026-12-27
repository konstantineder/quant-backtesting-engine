from typing import TypeAlias
from .._backtesting import MeanReversionJob, SmaCrossoverJob, StatefulSmaCrossoverJob, GraphJob
from .contracts import PythonBacktestJob

BatchJob: TypeAlias = (
    MeanReversionJob
    | SmaCrossoverJob
    | StatefulSmaCrossoverJob
    | GraphJob
    | PythonBacktestJob
)
