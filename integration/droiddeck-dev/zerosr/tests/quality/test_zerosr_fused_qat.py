"""ZeroSR QAT dispatch, including optional CUDA forward, backward and capture checks."""

import importlib.util
import os
import sys
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

SPATIAL = Path(__file__).resolve().parents[2] / "spatial"


@unittest.skipUnless(
    importlib.util.find_spec("torch") and importlib.util.find_spec("numpy"),
    "needs the ZeroSR training environment",
)
class FusedQAT(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        import torch

        torch.set_num_threads(1)
        cls.torch = torch

    def setUp(self):
        self.enterContext(patch.object(sys, "path", [str(SPATIAL), *sys.path]))
        # Restore only sibling imports. Triton's native bindings must stay loaded.
        for name in ("qat", "qat_cuda", "knots", "htp"):
            if name in sys.modules:
                self.addCleanup(sys.modules.__setitem__, name, sys.modules.pop(name))
            else:
                self.addCleanup(sys.modules.pop, name, None)
        import qat

        self.qat = qat
        self.spans = qat.NPU5_SPANS
        self.enterContext(patch.dict(os.environ, ZEROSR_FUSED_QAT="auto"))

    def test_scoped_training_and_opt_out(self):
        q = self.qat
        backend = Mock()
        with patch.dict(sys.modules, qat_cuda=backend):
            for device, spans in (
                ("cpu", self.spans),
                ("cuda", None),
                ("cuda", (0.4, 0.3, 0.2)),
            ):
                with q.training_activations(device, spans):
                    self.assertIsNone(q._activation.get())
            backend.verify.assert_not_called()
            with self.assertRaisesRegex(ValueError, "interrupt"):
                with q.training_activations("cuda", self.spans):
                    self.assertIs(q._activation.get(), backend)
                    with (
                        patch.dict(os.environ, ZEROSR_FUSED_QAT="0"),
                        q.training_activations("cuda", self.spans),
                    ):
                        self.assertIsNone(q._activation.get())
                    self.assertIs(q._activation.get(), backend)
                    raise ValueError("interrupt")
            self.assertIsNone(q._activation.get())
            backend.verify.assert_called_once_with(
                "cuda", self.spans, q.rounding, q.quant
            )

    def test_preflight_failure_or_missing_triton(self):
        q = self.qat
        broken = Mock()
        broken.verify.side_effect = RuntimeError("different clamp")
        for backend in (None, broken):
            with patch.dict(sys.modules, qat_cuda=backend):
                with self.assertWarnsRegex(UserWarning, "PyTorch quantization"):
                    with q.training_activations("cuda", self.spans):
                        self.assertIsNone(q._activation.get())
                with patch.dict(os.environ, ZEROSR_FUSED_QAT="1"):
                    with self.assertRaises((ImportError, RuntimeError)):
                        with q.training_activations("cuda", self.spans):
                            self.fail("a required backend must fail explicitly")

    def test_oom_is_not_an_optional_backend_failure(self):
        backend = Mock()
        backend.verify.side_effect = self.torch.cuda.OutOfMemoryError("occupied")
        with patch.dict(sys.modules, qat_cuda=backend):
            with self.assertRaises(self.torch.cuda.OutOfMemoryError):
                with self.qat.training_activations("cuda", self.spans):
                    self.fail("must not continue")

    @unittest.skipUnless(
        os.getenv("ZEROSR_TEST_CUDA") == "1", "explicit laptop CUDA check"
    )
    def test_cuda_activations_and_graph_replay(self):
        q, torch = self.qat, self.torch
        torch.manual_seed(22)
        with q.training_activations("cuda", self.spans):
            cuda = q._activation.get()
            self.assertIsNotNone(cuda)
            for r in self.spans:
                for layout in (torch.contiguous_format, torch.channels_last):
                    x = torch.randn(7, 16, 13, 17, device="cuda").to(
                        memory_format=layout
                    )
                    x = (x * 0.18).requires_grad_()
                    lo = x.new_tensor(-0.27 * r)
                    for old, new in (
                        (
                            q.rounding(x * (127.5 / r)).clamp(-128, 127) * (r / 127.5),
                            cuda.symmetric(x, r),
                        ),
                        (q.quant(x, lo, r), cuda.asymmetric(x, lo, r)),
                    ):
                        dy = torch.randn(7, 16, 17, 13, device="cuda").transpose(-1, -2)
                        self.assertTrue(torch.equal(old, new))
                        (ga,) = torch.autograd.grad(old, x, dy)
                        (gb,) = torch.autograd.grad(new, x, dy)
                        self.assertTrue(torch.equal(ga, gb))
        # One realistic 5x5 projection, including quantized slopes and residual head.
        from types import SimpleNamespace

        weights = [
            torch.randn(o, i, k, k, device="cuda").requires_grad_()
            for o, i, k in ((32, 1, 5), (16, 32, 3), (16, 16, 3))
        ]
        head = torch.randn(4, 16, device="cuda").requires_grad_()
        slopes = [
            torch.rand(w.shape[0], device="cuda").requires_grad_() for w in weights
        ]
        model = SimpleNamespace(kernels=lambda _: (weights, head), slope=slopes)
        y = torch.rand(2, 28, 28, device="cuda")

        def step():
            pred = q.project(model, y, None, self.spans, zero_hidden=True)
            grads = torch.autograd.grad(pred.square().mean(), [*weights, head, *slopes])
            return pred.detach(), torch.cat([g.flatten() for g in grads])

        with q.training_activations("cuda", self.spans):
            stream = torch.cuda.Stream()
            stream.wait_stream(torch.cuda.current_stream())
            with torch.cuda.stream(stream):
                for _ in range(3):
                    step()
            torch.cuda.current_stream().wait_stream(stream)
            graph = torch.cuda.CUDAGraph()
            with torch.cuda.graph(graph):
                actual, g = step()
        for _ in range(3):
            y.uniform_()
            expected, reference = step()
            graph.replay()
            self.assertTrue(torch.equal(actual, expected))
            self.assertLess(float((g - reference).norm() / reference.norm()), 2.0e-5)


if __name__ == "__main__":
    unittest.main()
