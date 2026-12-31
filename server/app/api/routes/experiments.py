from fastapi import APIRouter, HTTPException, Request

from ...config import ROOT
from ...experiments.service import ExperimentService

router = APIRouter()


@router.get("/experiments")
def experiments(request: Request):
    root = ROOT / "experiments" / "results"
    return {"items": ExperimentService(root).list_results()}


@router.get("/experiments/{name}")
def experiment(request: Request, name: str):
    root = ROOT / "experiments" / "results"
    try:
        return ExperimentService(root).get_result(name)
    except ValueError as exc:
        raise HTTPException(422, str(exc)) from exc
    except FileNotFoundError as exc:
        raise HTTPException(404, "experiment result not found") from exc
